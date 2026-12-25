use a429_core::{A429Command, FlightSimulator};
use clap::Parser;
use rumqttc::{AsyncClient, Event, Incoming, LastWill, MqttOptions, QoS};
use std::sync::Arc;
use std::time::Duration;
use tokio::sync::Mutex;
use tracing::{info, warn};

#[derive(Parser, Debug)]
#[command(
    name = "a429-sim",
    about = "Simulated ARINC 429 telemetry publisher over MQTT"
)]
struct Args {
    #[arg(long, env = "MQTT_HOST", default_value = "127.0.0.1")]
    mqtt_host: String,

    #[arg(long, env = "MQTT_PORT", default_value_t = 1883)]
    mqtt_port: u16,

    #[arg(long, env = "A429_HZ", default_value_t = 10)]
    hz: u64,
}

#[tokio::main]
async fn main() -> anyhow::Result<()> {
    tracing_subscriber::fmt()
        .with_env_filter(
            tracing_subscriber::EnvFilter::try_from_default_env()
                .unwrap_or_else(|_| "a429_sim=info".into()),
        )
        .init();

    let args = Args::parse();
    info!(
        host = %args.mqtt_host,
        port = args.mqtt_port,
        hz = args.hz,
        "Starting a429-sim daemon"
    );

    let mut mqttoptions = MqttOptions::new("aircraft-a429-sim", &args.mqtt_host, args.mqtt_port);
    mqttoptions.set_keep_alive(Duration::from_secs(30));
    mqttoptions.set_last_will(LastWill::new(
        "aircraft/system/health/a429-sim",
        r#"{"service":"a429-sim","status":"offline"}"#,
        QoS::AtLeastOnce,
        true,
    ));

    let (client, mut eventloop) = AsyncClient::new(mqttoptions, 64);
    let sim = Arc::new(Mutex::new(FlightSimulator::new()));

    // Task 1: Handle MQTT connection + incoming simulation commands
    let sim_cmd = Arc::clone(&sim);
    let client_sub = client.clone();
    tokio::spawn(async move {
        loop {
            match eventloop.poll().await {
                Ok(Event::Incoming(Incoming::ConnAck(_))) => {
                    info!("Connected to MQTT broker");
                    let _ = client_sub
                        .subscribe("aircraft/a429/cmd", QoS::AtLeastOnce)
                        .await;
                    let _ = client_sub
                        .publish(
                            "aircraft/system/health/a429-sim",
                            QoS::AtLeastOnce,
                            true,
                            r#"{"service":"a429-sim","status":"online"}"#,
                        )
                        .await;
                }
                Ok(Event::Incoming(Incoming::Publish(p))) if p.topic == "aircraft/a429/cmd" => {
                    match serde_json::from_slice::<A429Command>(&p.payload) {
                        Ok(cmd) => {
                            info!(?cmd, "Applying A429 simulator command");
                            sim_cmd.lock().await.apply_command(cmd);
                        }
                        Err(err) => warn!(%err, "Invalid A429 command payload"),
                    }
                }
                Ok(_) => {}
                Err(err) => {
                    warn!(%err, "MQTT eventloop error, retrying...");
                    tokio::time::sleep(Duration::from_secs(2)).await;
                }
            }
        }
    });

    // Task 2: Publish ARINC 429 frames at configured Hz
    let hz = args.hz.clamp(1, 50);
    let dt_sec = 1.0 / (hz as f64);
    let mut ticker = tokio::time::interval(Duration::from_millis(1000 / hz));

    loop {
        ticker.tick().await;
        let frame = {
            let mut guard = sim.lock().await;
            guard.step(dt_sec)
        };

        if let Ok(payload) = serde_json::to_vec(&frame) {
            let _ = client
                .publish("aircraft/a429/frame", QoS::AtMostOnce, false, payload)
                .await;
        }
    }
}
