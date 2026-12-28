use std::path::Path;

use aircraft_topics::{LogReady, LogRequest};
use chrono::Utc;
use tokio::fs;
use tokio::process::Command;

async fn capture(program: &str, args: &[&str]) -> String {
    match Command::new(program).args(args).output().await {
        Ok(out) => {
            let text = String::from_utf8_lossy(&out.stdout).trim().to_string();
            if text.is_empty() {
                String::from_utf8_lossy(&out.stderr).trim().to_string()
            } else {
                text
            }
        }
        Err(err) => format!("<unavailable: {err}>"),
    }
}

pub async fn generate_log_bundle(req: &LogRequest, target: &str, output_dir: &Path) -> LogReady {
    let lines = match req.validate() {
        Ok(n) => n,
        Err(err) => {
            return LogReady {
                req_id: req.req_id.clone(),
                target: target.to_string(),
                ok: false,
                filename: None,
                size_bytes: 0,
                error: Some(err.to_string()),
            };
        }
    };

    if let Err(err) = fs::create_dir_all(output_dir).await {
        return LogReady {
            req_id: req.req_id.clone(),
            target: target.to_string(),
            ok: false,
            filename: None,
            size_bytes: 0,
            error: Some(format!("failed to create output dir: {err}")),
        };
    }

    let now = Utc::now().to_rfc3339();
    let uname = capture("uname", &["-a"]).await;
    let uptime = capture("uptime", &[]).await;
    let disk = capture("df", &["-h"]).await;

    let report = format!(
        "=== Aircraft System Log Bundle ===\n\
         generated_at: {now}\n\
         req_id: {}\n\
         target: {target}\n\
         requested_lines: {lines}\n\
         \n\
         --- uname -a ---\n\
         {uname}\n\
         \n\
         --- uptime ---\n\
         {uptime}\n\
         \n\
         --- df -h ---\n\
         {disk}\n",
        req.req_id
    );

    let filename = format!("system-logs-{}.log", req.req_id);
    let file_path = output_dir.join(&filename);
    if let Err(err) = fs::write(&file_path, report.as_bytes()).await {
        return LogReady {
            req_id: req.req_id.clone(),
            target: target.to_string(),
            ok: false,
            filename: None,
            size_bytes: 0,
            error: Some(format!("failed to write log bundle: {err}")),
        };
    }

    LogReady {
        req_id: req.req_id.clone(),
        target: target.to_string(),
        ok: true,
        filename: Some(filename),
        size_bytes: report.len() as u64,
        error: None,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[tokio::test]
    async fn generates_bundle_file_and_rejects_bad_req_id() {
        let dir = std::env::temp_dir().join(format!("log-collector-test-{}", std::process::id()));
        let req = LogRequest {
            req_id: "unit-1".into(),
            lines: Some(50),
        };
        let ready = generate_log_bundle(&req, "local", &dir).await;
        assert!(ready.ok, "{:?}", ready.error);
        let fname = ready.filename.unwrap();
        assert_eq!(fname, "system-logs-unit-1.log");
        let content = fs::read_to_string(dir.join(&fname)).await.unwrap();
        assert!(content.contains("Aircraft System Log Bundle"));
        assert!(content.contains("req_id: unit-1"));

        let bad = LogRequest {
            req_id: "../evil".into(),
            lines: None,
        };
        let bad_ready = generate_log_bundle(&bad, "local", &dir).await;
        assert!(!bad_ready.ok);
        let _ = fs::remove_dir_all(&dir).await;
    }
}
