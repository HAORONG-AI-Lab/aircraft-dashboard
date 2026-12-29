/** @type {import("guard-ai").GuardConfig} */
export default {
  stack: "drogon",
  tools: ["antigravity"],
  burnIn: true,
  strictReact: false,
  verify: {
    cmd: "python3 scripts/e2e-check.py",
    url: "http://127.0.0.1:3001",
  },
};
