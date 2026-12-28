mod collector;

use std::path::PathBuf;
use std::sync::Arc;
use std::time::Duration;

use aircraft_topics::{
    LogRequest, health_topic, logs_ready_topic, logs_request_topic, parse_logs_request_target,
};
use anyhow::{Context, Result};
use clap::Parser;
use collector::generate_log_bundle;
use rumqttc::{AsyncClient, Event, Incoming, LastWill, MqttOptions, QoS};
use tracing::{info, warn};

const SERVICE_NAME: &str = "log-collector";

#[derive(Parser, Debug)]
#[command(
    name = "log-collector",
    about = "Generates system log bundles on MQTT request for Drogon download"
)]
struct Args {
    #[arg(long, env = "MQTT_HOST", default_value = "127.0.0.1")]
    mqtt_host: String,

    #[arg(long, env = "MQTT_PORT", default_value_t = 1883)]
    mqtt_port: u16,

    #[arg(long, env = "LOG_COLLECTOR_TARGET", default_value = "local")]
    target: String,

    #[arg(long, env = "LOG_COLLECTOR_DIR", default_value = "data/logs")]
    output_dir: PathBuf,
}

#[tokio::main]
async fn main() -> Result<()> {
    tracing_subscriber::fmt()
        .with_env_filter(
            tracing_subscriber::EnvFilter::try_from_default_env()
                .unwrap_or_else(|_| tracing_subscriber::EnvFilter::new("info")),
        )
        .init();

    let args = Args::parse();
    let req_topic = logs_request_topic(&args.target).context("invalid --target")?;
    let my_health_topic = health_topic(SERVICE_NAME)?;
    let out_dir = Arc::new(args.output_dir);

    let client_id = format!("aircraft-{SERVICE_NAME}-{}", args.target);
    let mut opts = MqttOptions::new(client_id, &args.mqtt_host, args.mqtt_port);
    opts.set_keep_alive(Duration::from_secs(30));
    opts.set_last_will(LastWill::new(
        &my_health_topic,
        r#"{"status":"offline"}"#,
        QoS::AtLeastOnce,
        true,
    ));

    let (client, mut eventloop) = AsyncClient::new(opts, 32);
    info!(
        host = %args.mqtt_host,
        port = args.mqtt_port,
        topic = %req_topic,
        output_dir = %out_dir.display(),
        "starting log-collector"
    );

    loop {
        match eventloop.poll().await {
            Ok(Event::Incoming(Incoming::ConnAck(_))) => {
                info!(topic = %req_topic, "connected to MQTT broker");
                let _ = client.subscribe(&req_topic, QoS::AtLeastOnce).await;
                let _ = client
                    .publish(
                        &my_health_topic,
                        QoS::AtLeastOnce,
                        true,
                        format!(r#"{{"status":"online","target":"{}"}}"#, args.target),
                    )
                    .await;
            }
            Ok(Event::Incoming(Incoming::Publish(msg))) => {
                if parse_logs_request_target(&msg.topic) != Some(args.target.as_str()) {
                    continue;
                }
                let req: LogRequest = match serde_json::from_slice(&msg.payload) {
                    Ok(r) => r,
                    Err(err) => {
                        warn!(error = %err, "ignoring invalid log request payload");
                        continue;
                    }
                };

                let client_clone = client.clone();
                let target_clone = args.target.clone();
                let dir_clone = Arc::clone(&out_dir);
                tokio::spawn(async move {
                    let ready = generate_log_bundle(&req, &target_clone, &dir_clone).await;
                    if let Ok(ready_topic) = logs_ready_topic(&req.req_id) {
                        if let Ok(payload) = serde_json::to_vec(&ready) {
                            let _ = client_clone
                                .publish(&ready_topic, QoS::AtLeastOnce, false, payload)
                                .await;
                        }
                    }
                });
            }
            Ok(_) => {}
            Err(err) => {
                warn!(error = %err, "MQTT connection error, retrying");
                tokio::time::sleep(Duration::from_secs(1)).await;
            }
        }
    }
}
