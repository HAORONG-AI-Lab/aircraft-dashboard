use std::collections::HashSet;
use std::process::Stdio;
use std::time::{Duration, Instant};

use aircraft_topics::{CommandOutput, CommandRequest, CommandResult, OutputStream};
use tokio::io::AsyncReadExt;
use tokio::process::Command;

pub const DEFAULT_ALLOWED_COMMANDS: &[&str] = &[
    "date", "df", "echo", "hostname", "uname", "uptime", "whoami",
];

pub const MAX_OUTPUT_BYTES: usize = 64 * 1024;

pub fn build_allowlist(extra: &[String]) -> HashSet<String> {
    let mut set: HashSet<String> = DEFAULT_ALLOWED_COMMANDS
        .iter()
        .map(|s| (*s).to_string())
        .collect();
    for item in extra {
        for part in item.split(',') {
            let trimmed = part.trim();
            if !trimmed.is_empty() {
                set.insert(trimmed.to_string());
            }
        }
    }
    set
}

async fn read_capped<R: tokio::io::AsyncRead + Unpin>(
    mut reader: R,
    max_bytes: usize,
) -> (String, bool) {
    let mut buf = Vec::with_capacity(4096);
    let mut chunk = [0u8; 2048];
    let mut truncated = false;
    loop {
        match reader.read(&mut chunk).await {
            Ok(0) => break,
            Ok(n) => {
                let remaining = max_bytes.saturating_sub(buf.len());
                if remaining == 0 {
                    truncated = true;
                    break;
                }
                let take = n.min(remaining);
                buf.extend_from_slice(&chunk[..take]);
                if take < n {
                    truncated = true;
                    break;
                }
            }
            Err(_) => break,
        }
    }
    (String::from_utf8_lossy(&buf).into_owned(), truncated)
}

pub async fn execute_command(
    req: &CommandRequest,
    target: &str,
    allowlist: &HashSet<String>,
) -> (Vec<CommandOutput>, CommandResult) {
    let start = Instant::now();
    let timeout_ms = match req.validate() {
        Ok(ms) => ms,
        Err(err) => {
            return (
                Vec::new(),
                CommandResult {
                    req_id: req.req_id.clone(),
                    target: target.to_string(),
                    command: req.command.clone(),
                    ok: false,
                    exit_code: None,
                    error: Some(err.to_string()),
                    duration_ms: start.elapsed().as_millis() as u64,
                },
            );
        }
    };

    if !allowlist.contains(&req.command) {
        return (
            Vec::new(),
            CommandResult {
                req_id: req.req_id.clone(),
                target: target.to_string(),
                command: req.command.clone(),
                ok: false,
                exit_code: None,
                error: Some(format!("command '{}' is not allowlisted", req.command)),
                duration_ms: start.elapsed().as_millis() as u64,
            },
        );
    }

    let mut child = match Command::new(&req.command)
        .args(&req.args)
        .stdin(Stdio::null())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .kill_on_drop(true)
        .spawn()
    {
        Ok(c) => c,
        Err(err) => {
            return (
                Vec::new(),
                CommandResult {
                    req_id: req.req_id.clone(),
                    target: target.to_string(),
                    command: req.command.clone(),
                    ok: false,
                    exit_code: None,
                    error: Some(format!("failed to spawn '{}': {err}", req.command)),
                    duration_ms: start.elapsed().as_millis() as u64,
                },
            );
        }
    };

    let stdout_pipe = child.stdout.take();
    let stderr_pipe = child.stderr.take();

    let run_fut = async {
        let stdout_task = async {
            match stdout_pipe {
                Some(p) => read_capped(p, MAX_OUTPUT_BYTES).await,
                None => (String::new(), false),
            }
        };
        let stderr_task = async {
            match stderr_pipe {
                Some(p) => read_capped(p, MAX_OUTPUT_BYTES).await,
                None => (String::new(), false),
            }
        };
        let (out, err) = tokio::join!(stdout_task, stderr_task);
        let status = child.wait().await;
        (out, err, status)
    };

    match tokio::time::timeout(Duration::from_millis(timeout_ms), run_fut).await {
        Ok(((stdout, out_trunc), (stderr, err_trunc), status_res)) => {
            let mut outputs = Vec::new();
            if !stdout.is_empty() {
                outputs.push(CommandOutput {
                    req_id: req.req_id.clone(),
                    stream: OutputStream::Stdout,
                    data: if out_trunc {
                        format!("{stdout}\n...[truncated]")
                    } else {
                        stdout
                    },
                });
            }
            if !stderr.is_empty() {
                outputs.push(CommandOutput {
                    req_id: req.req_id.clone(),
                    stream: OutputStream::Stderr,
                    data: if err_trunc {
                        format!("{stderr}\n...[truncated]")
                    } else {
                        stderr
                    },
                });
            }

            let duration_ms = start.elapsed().as_millis() as u64;
            match status_res {
                Ok(status) => {
                    let exit_code = status.code();
                    let ok = status.success();
                    (
                        outputs,
                        CommandResult {
                            req_id: req.req_id.clone(),
                            target: target.to_string(),
                            command: req.command.clone(),
                            ok,
                            exit_code,
                            error: if ok {
                                None
                            } else {
                                Some(format!("exited with code {:?}", exit_code))
                            },
                            duration_ms,
                        },
                    )
                }
                Err(err) => (
                    outputs,
                    CommandResult {
                        req_id: req.req_id.clone(),
                        target: target.to_string(),
                        command: req.command.clone(),
                        ok: false,
                        exit_code: None,
                        error: Some(err.to_string()),
                        duration_ms,
                    },
                ),
            }
        }
        Err(_) => {
            let _ = child.kill().await;
            (
                Vec::new(),
                CommandResult {
                    req_id: req.req_id.clone(),
                    target: target.to_string(),
                    command: req.command.clone(),
                    ok: false,
                    exit_code: None,
                    error: Some(format!("timed out after {timeout_ms}ms")),
                    duration_ms: start.elapsed().as_millis() as u64,
                },
            )
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[tokio::test]
    async fn executes_allowlisted_command_without_shell() {
        let allow = build_allowlist(&[]);
        let req = CommandRequest {
            req_id: "t1".into(),
            command: "echo".into(),
            args: vec!["hello".into(), "$(whoami)".into()],
            timeout_ms: Some(2000),
        };
        let (outputs, result) = execute_command(&req, "local", &allow).await;
        assert!(result.ok, "{:?}", result.error);
        assert_eq!(result.exit_code, Some(0));
        assert_eq!(outputs.len(), 1);
        assert_eq!(outputs[0].stream, OutputStream::Stdout);
        assert_eq!(outputs[0].data.trim(), "hello $(whoami)");
    }

    #[tokio::test]
    async fn rejects_disallowed_command() {
        let allow = build_allowlist(&[]);
        let req = CommandRequest {
            req_id: "t2".into(),
            command: "rm".into(),
            args: vec!["-rf".into(), "/".into()],
            timeout_ms: None,
        };
        let (outputs, result) = execute_command(&req, "local", &allow).await;
        assert!(!result.ok);
        assert!(outputs.is_empty());
        assert!(result.error.unwrap().contains("not allowlisted"));
    }

    #[tokio::test]
    async fn rejects_shell_path_injection() {
        let allow = build_allowlist(&["/bin/sh".into()]);
        let req = CommandRequest {
            req_id: "t3".into(),
            command: "/bin/sh".into(),
            args: vec!["-c".into(), "echo pwned".into()],
            timeout_ms: None,
        };
        let (_outputs, result) = execute_command(&req, "local", &allow).await;
        assert!(!result.ok);
        assert!(result.error.unwrap().contains("command name"));
    }

    #[tokio::test]
    async fn enforces_timeout() {
        let allow = build_allowlist(&["sleep".into()]);
        let req = CommandRequest {
            req_id: "t4".into(),
            command: "sleep".into(),
            args: vec!["5".into()],
            timeout_ms: Some(150),
        };
        let (_outputs, result) = execute_command(&req, "local", &allow).await;
        assert!(!result.ok);
        assert!(result.error.unwrap().contains("timed out"));
    }
}
