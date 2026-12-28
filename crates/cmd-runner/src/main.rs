mod executor;

use std::sync::Arc;
use std::time::Duration;

use aircraft_topics::{
    CommandRequest, cmd_exec_topic, cmd_output_topic, cmd_result_topic, health_topic,
    parse_cmd_exec_target,
};
use anyhow::{Context, Result};
use clap::Parser;
use executor::{build_allowlist, execute_command};
use rumqttc::{AsyncClient, Event, Incoming, LastWill, MqttOptions, QoS};
use tracing::{info, warn};

const SERVICE_NAME: &str = "cmd-runner";

#[derive(Parser, Debug)]
#[command(
    name = "cmd-runner",
    about = "Standalone MQTT command runner daemon for the aircraft system"
)]
struct Args {
    #[arg(long, env = "MQTT_HOST", default_value = "127.0.0.1")]
    mqtt_host: String,

    #[arg(long, env = "MQTT_PORT", default_value_t = 1883)]
    mqtt_port: u16,

    #[arg(long, env = "CMD_RUNNER_TARGET", default_value = "local")]
    target: String,

    #[arg(long, env = "CMD_RUNNER_ALLOW")]
    allow: Vec<String>,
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
    let exec_topic = cmd_exec_topic(&args.target).context("invalid --target")?;
    let my_health_topic = health_topic(SERVICE_NAME)?;
    let allowlist = Arc::new(build_allowlist(&args.allow));

    let client_id = format!("aircraft-{SERVICE_NAME}-{}", args.target);
    let mut opts = MqttOptions::new(client_id, &args.mqtt_host, args.mqtt_port);
    opts.set_keep_alive(Duration::from_secs(30));
    opts.set_last_will(LastWill::new(
        &my_health_topic,
        r#"{"status":"offline"}"#,
        QoS::AtLeastOnce,
        true,
    ));

    let (client, mut eventloop) = AsyncClient::new(opts, 64);
    info!(
        host = %args.mqtt_host,
        port = args.mqtt_port,
        topic = %exec_topic,
        allowed = ?allowlist,
        "starting cmd-runner"
    );

    loop {
        match eventloop.poll().await {
            Ok(Event::Incoming(Incoming::ConnAck(_))) => {
                info!(topic = %exec_topic, "connected to MQTT broker");
                let _ = client.subscribe(&exec_topic, QoS::AtLeastOnce).await;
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
                if parse_cmd_exec_target(&msg.topic) != Some(args.target.as_str()) {
                    continue;
                }
                let req: CommandRequest = match serde_json::from_slice(&msg.payload) {
                    Ok(r) => r,
                    Err(err) => {
                        warn!(error = %err, "ignoring invalid command payload");
                        continue;
                    }
                };

                let client_clone = client.clone();
                let target_clone = args.target.clone();
                let allow_clone = Arc::clone(&allowlist);
                tokio::spawn(async move {
                    let (outputs, result) =
                        execute_command(&req, &target_clone, &allow_clone).await;
                    if let Ok(out_topic) = cmd_output_topic(&req.req_id) {
                        for chunk in outputs {
                            if let Ok(payload) = serde_json::to_vec(&chunk) {
                                let _ = client_clone
                                    .publish(&out_topic, QoS::AtMostOnce, false, payload)
                                    .await;
                            }
                        }
                    }
                    if let Ok(res_topic) = cmd_result_topic(&req.req_id) {
                        if let Ok(payload) = serde_json::to_vec(&result) {
                            let _ = client_clone
                                .publish(&res_topic, QoS::AtLeastOnce, false, payload)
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
