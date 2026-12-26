#!/usr/bin/env python3
import asyncio
import json
import os
import shutil
import subprocess
import tempfile
import time
import urllib.error
import urllib.request

import websockets

BROKER_PORT = int(os.environ.get("E2E_MQTT_PORT", "18883"))
SERVER_PORT = 3001
ADMIN_TOKEN = "e2e-admin-token"
BASE = f"http://127.0.0.1:{SERVER_PORT}"
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))


def http_req(method, path, token=None, body=None):
  data = json.dumps(body).encode() if body is not None else None
  req = urllib.request.Request(BASE + path, data=data, method=method)
  if body is not None:
    req.add_header("Content-Type", "application/json")
  if token:
    req.add_header("Authorization", f"Bearer {token}")
  try:
    with urllib.request.urlopen(req, timeout=3) as r:
      return r.status, r.read().decode()
  except urllib.error.HTTPError as e:
    return e.code, e.read().decode()


async def main():
  mosquitto_bin = shutil.which("mosquitto") or "/opt/homebrew/sbin/mosquitto"
  pub_bin = shutil.which("mosquitto_pub") or "/opt/homebrew/bin/mosquitto_pub"
  if not os.path.exists(mosquitto_bin) or not os.path.exists(pub_bin):
    raise RuntimeError("mosquitto / mosquitto_pub not found")

  with tempfile.TemporaryDirectory(prefix="drogon-e2e-") as tmpdir:
    conf_path = os.path.join(tmpdir, "mosquitto.conf")
    db_path = os.path.join(tmpdir, "users.db")
    with open(conf_path, "w") as f:
      f.write(f"listener {BROKER_PORT} 127.0.0.1\nallow_anonymous true\n")

    broker = subprocess.Popen(
        [mosquitto_bin, "-c", conf_path],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    time.sleep(0.3)

    env = os.environ.copy()
    env.update({
        "MQTT_HOST": "127.0.0.1",
        "MQTT_PORT": str(BROKER_PORT),
        "DROGON_API_TOKEN": ADMIN_TOKEN,
        "DROGON_USER_DB": db_path,
        "DROGON_CONFIG": os.path.join(ROOT, "config.json"),
    })
    server = subprocess.Popen(
        [os.path.join(ROOT, "build/drogon-dashboard-server")],
        cwd=ROOT,
        env=env,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
    )
    try:
      for _ in range(30):
        try:
          code, _ = http_req("GET", "/api/health")
          if code == 200:
            break
        except Exception:
          time.sleep(0.1)
      else:
        raise RuntimeError("drogon-dashboard-server failed to start")
      time.sleep(0.4)

      # 1. Open registration must be blocked (401)
      code, _ = http_req(
          "POST",
          "/api/auth/register",
          body={"username": "pilot1", "password": "strongpassword123"},
      )
      assert code == 401, f"expected 401 for unauth register, got {code}"
      print("PASS  unauth POST /api/auth/register -> 401")

      # 2. Admin-token register -> login -> /api/protected
      code, _ = http_req(
          "POST",
          "/api/auth/register",
          token=ADMIN_TOKEN,
          body={"username": "pilot1", "password": "strongpassword123"},
      )
      assert code == 201, f"expected 201 for auth register, got {code}"
      code, body = http_req(
          "POST",
          "/api/auth/login",
          body={"username": "pilot1", "password": "strongpassword123"},
      )
      assert code == 200, f"expected 200 for login, got {code}: {body}"
      user_token = json.loads(body)["token"]
      code, _ = http_req("GET", "/api/protected", token=user_token)
      assert code == 200, f"expected 200 for /api/protected, got {code}"
      print("PASS  register (201) -> login (200) -> /api/protected (200)")

      # 3. Telemetry before any MQTT data -> 503 (never fake stub data)
      code, _ = http_req("GET", "/api/v1/telemetry", token=user_token)
      assert code == 503, f"expected 503 before MQTT telemetry, got {code}"
      print("PASS  GET /api/v1/telemetry empty -> 503")

      # 4. WebSocket auth + ping/pong + allowlisted live MQTT push
      unauth_rejected = False
      try:
        async with websockets.connect(
            f"ws://127.0.0.1:{SERVER_PORT}/ws", open_timeout=2
        ) as ws:
          try:
            await asyncio.wait_for(ws.recv(), timeout=1.0)
          except websockets.exceptions.ConnectionClosed:
            unauth_rejected = True
      except Exception:
        unauth_rejected = True
      assert unauth_rejected, "expected unauthenticated WS rejection"
      print("PASS  WS /ws unauth rejected")

      async with websockets.connect(
          f"ws://127.0.0.1:{SERVER_PORT}/ws?token={user_token}", open_timeout=2
      ) as ws:
        await ws.send("ping")
        pong = json.loads(await asyncio.wait_for(ws.recv(), timeout=2.0))
        assert pong.get("type") == "pong"
        print("PASS  WS /ws ping -> pong")

        subprocess.check_call([
            pub_bin, "-h", "127.0.0.1", "-p", str(BROKER_PORT),
            "-t", "aircraft/uci/state/wireless", "-m", '{"key":"secret"}',
        ])
        subprocess.check_call([
            pub_bin, "-h", "127.0.0.1", "-p", str(BROKER_PORT),
            "-t", "aircraft/telemetry/flight", "-m", '{"altitude_ft":32000,"phase":"climb"}',
        ])
        msg = json.loads(await asyncio.wait_for(ws.recv(), timeout=3.0))
        assert msg["topic"] == "aircraft/telemetry/flight"
        assert msg["payload"]["altitude_ft"] == 32000
        print("PASS  MQTT -> WS push (allowed only; sensitive topic filtered)")

      # 5. HTTP live telemetry & topic allowlist
      code, body = http_req("GET", "/api/v1/telemetry", token=user_token)
      assert code == 200, f"expected 200 telemetry, got {code}: {body}"
      telem = json.loads(body)
      assert telem["source"] == "mqtt"
      assert telem["telemetry"]["altitude_ft"] == 32000
      print("PASS  GET /api/v1/telemetry live MQTT -> 200")

      code, body = http_req("GET", "/api/v1/topics", token=user_token)
      assert code == 200 and json.loads(body)["topics"] == ["aircraft/telemetry/flight"]
      code, _ = http_req(
          "GET", "/api/v1/topics?topic=aircraft/uci/state/wireless", token=user_token
      )
      assert code == 403
      code, _ = http_req(
          "GET", "/api/v1/topics?topic=aircraft/../secret", token=user_token
      )
      assert code == 400
      print("PASS  GET /api/v1/topics allowlist (200 / 403 / 400)")

      # 6. /api/auth/me and /api/auth/logout revoke session token
      code, body = http_req("GET", "/api/auth/me", token=user_token)
      assert code == 200 and json.loads(body)["username"] == "pilot1"
      code, body = http_req("POST", "/api/auth/logout", token=user_token)
      assert code == 200 and json.loads(body)["status"] == "logged_out"
      code, _ = http_req("GET", "/api/auth/me", token=user_token)
      assert code == 401
      code, _ = http_req("GET", "/api/protected", token=user_token)
      assert code == 401
      print("PASS  GET /api/auth/me (200) -> POST /api/auth/logout (200) -> revoked (401)")

      print("ALL DROGON E2E CHECKS PASSED")
    finally:
      server.terminate()
      broker.terminate()
      try:
        server.wait(timeout=3)
      except Exception:
        server.kill()
      try:
        broker.wait(timeout=3)
      except Exception:
        broker.kill()


if __name__ == "__main__":
  asyncio.run(main())
