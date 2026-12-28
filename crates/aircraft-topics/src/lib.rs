use serde::{Deserialize, Serialize};
use thiserror::Error;

pub const PREFIX: &str = "aircraft";

pub const ALL_AIRCRAFT_FILTER: &str = "aircraft/#";

pub const SYSTEM_STATS: &str = "aircraft/system/stats";
pub const SYSTEM_HEALTH_PREFIX: &str = "aircraft/system/health/";

pub const UCI_CMD_FILTER: &str = "aircraft/uci/cmd/#";
pub const UCI_CMD_PREFIX: &str = "aircraft/uci/cmd/";
pub const UCI_STATE_PREFIX: &str = "aircraft/uci/state/";
pub const UCI_ACK_FILTER: &str = "aircraft/uci/ack/#";
pub const UCI_ACK_PREFIX: &str = "aircraft/uci/ack/";

pub const A429_FRAME: &str = "aircraft/a429/frame";
pub const A429_CMD: &str = "aircraft/a429/cmd";

pub const CMD_EXEC_PREFIX: &str = "aircraft/cmd/exec/";
pub const CMD_EXEC_FILTER: &str = "aircraft/cmd/exec/#";
pub const CMD_OUTPUT_PREFIX: &str = "aircraft/cmd/output/";
pub const CMD_OUTPUT_FILTER: &str = "aircraft/cmd/output/#";
pub const CMD_RESULT_PREFIX: &str = "aircraft/cmd/result/";
pub const CMD_RESULT_FILTER: &str = "aircraft/cmd/result/#";

pub const LOGS_REQUEST_PREFIX: &str = "aircraft/logs/request/";
pub const LOGS_REQUEST_FILTER: &str = "aircraft/logs/request/#";
pub const LOGS_READY_PREFIX: &str = "aircraft/logs/ready/";
pub const LOGS_READY_FILTER: &str = "aircraft/logs/ready/#";

pub const DEFAULT_CMD_TIMEOUT_MS: u64 = 10_000;
pub const MAX_CMD_TIMEOUT_MS: u64 = 60_000;
pub const MAX_CMD_ARGS: usize = 32;
pub const MAX_CMD_ARG_LEN: usize = 512;

#[derive(Debug, Error, PartialEq, Eq)]
pub enum TopicError {
    #[error("invalid topic segment: {0}")]
    InvalidSegment(String),
    #[error("command name must not be empty or contain path separators")]
    InvalidCommand,
    #[error("too many arguments (max {MAX_CMD_ARGS})")]
    TooManyArgs,
    #[error("argument exceeds max length ({MAX_CMD_ARG_LEN})")]
    ArgTooLong,
    #[error("invalid timeout_ms: must be between 1 and {MAX_CMD_TIMEOUT_MS}")]
    InvalidTimeout,
}

pub fn is_safe_segment(seg: &str) -> bool {
    !seg.is_empty()
        && seg.len() <= 64
        && !seg.contains("..")
        && seg
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || matches!(b, b'_' | b'-' | b':' | b'@'))
}

pub fn health_topic(service: &str) -> Result<String, TopicError> {
    if !is_safe_segment(service) {
        return Err(TopicError::InvalidSegment(service.to_string()));
    }
    Ok(format!("{SYSTEM_HEALTH_PREFIX}{service}"))
}

pub fn uci_cmd_topic(pkg: &str, section: &str) -> Result<String, TopicError> {
    if !is_safe_segment(pkg) {
        return Err(TopicError::InvalidSegment(pkg.to_string()));
    }
    if !is_safe_segment(section) {
        return Err(TopicError::InvalidSegment(section.to_string()));
    }
    Ok(format!("{UCI_CMD_PREFIX}{pkg}/{section}"))
}

pub fn uci_state_topic(pkg: &str) -> Result<String, TopicError> {
    if !is_safe_segment(pkg) {
        return Err(TopicError::InvalidSegment(pkg.to_string()));
    }
    Ok(format!("{UCI_STATE_PREFIX}{pkg}"))
}

pub fn uci_ack_topic(req_id: &str) -> Result<String, TopicError> {
    if !is_safe_segment(req_id) {
        return Err(TopicError::InvalidSegment(req_id.to_string()));
    }
    Ok(format!("{UCI_ACK_PREFIX}{req_id}"))
}

pub fn cmd_exec_topic(target: &str) -> Result<String, TopicError> {
    if !is_safe_segment(target) {
        return Err(TopicError::InvalidSegment(target.to_string()));
    }
    Ok(format!("{CMD_EXEC_PREFIX}{target}"))
}

pub fn cmd_output_topic(req_id: &str) -> Result<String, TopicError> {
    if !is_safe_segment(req_id) {
        return Err(TopicError::InvalidSegment(req_id.to_string()));
    }
    Ok(format!("{CMD_OUTPUT_PREFIX}{req_id}"))
}

pub fn cmd_result_topic(req_id: &str) -> Result<String, TopicError> {
    if !is_safe_segment(req_id) {
        return Err(TopicError::InvalidSegment(req_id.to_string()));
    }
    Ok(format!("{CMD_RESULT_PREFIX}{req_id}"))
}

pub fn parse_cmd_exec_target(topic: &str) -> Option<&str> {
    let target = topic.strip_prefix(CMD_EXEC_PREFIX)?;
    if target.contains('/') || !is_safe_segment(target) {
        return None;
    }
    Some(target)
}

pub fn logs_request_topic(target: &str) -> Result<String, TopicError> {
    if !is_safe_segment(target) {
        return Err(TopicError::InvalidSegment(target.to_string()));
    }
    Ok(format!("{LOGS_REQUEST_PREFIX}{target}"))
}

pub fn logs_ready_topic(req_id: &str) -> Result<String, TopicError> {
    if !is_safe_segment(req_id) {
        return Err(TopicError::InvalidSegment(req_id.to_string()));
    }
    Ok(format!("{LOGS_READY_PREFIX}{req_id}"))
}

pub fn parse_logs_request_target(topic: &str) -> Option<&str> {
    let target = topic.strip_prefix(LOGS_REQUEST_PREFIX)?;
    if target.contains('/') || !is_safe_segment(target) {
        return None;
    }
    Some(target)
}

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, Eq)]
pub struct LogRequest {
    pub req_id: String,
    #[serde(default)]
    pub lines: Option<usize>,
}

impl LogRequest {
    pub fn validate(&self) -> Result<usize, TopicError> {
        if !is_safe_segment(&self.req_id) {
            return Err(TopicError::InvalidSegment(self.req_id.clone()));
        }
        Ok(self.lines.unwrap_or(200).clamp(1, 5_000))
    }
}

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, Eq)]
pub struct LogReady {
    pub req_id: String,
    pub target: String,
    pub ok: bool,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub filename: Option<String>,
    pub size_bytes: u64,
    #[serde(default)]
    pub compressed: bool,
    #[serde(default)]
    pub encrypted: bool,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub error: Option<String>,
}

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, Eq)]
pub struct CommandRequest {
    pub req_id: String,
    pub command: String,
    #[serde(default)]
    pub args: Vec<String>,
    #[serde(default)]
    pub timeout_ms: Option<u64>,
}

impl CommandRequest {
    pub fn validate(&self) -> Result<u64, TopicError> {
        if !is_safe_segment(&self.req_id) {
            return Err(TopicError::InvalidSegment(self.req_id.clone()));
        }
        if self.command.is_empty()
            || self.command.len() > 64
            || !self
                .command
                .bytes()
                .all(|b| b.is_ascii_alphanumeric() || matches!(b, b'_' | b'-' | b'.'))
        {
            return Err(TopicError::InvalidCommand);
        }
        if self.args.len() > MAX_CMD_ARGS {
            return Err(TopicError::TooManyArgs);
        }
        for arg in &self.args {
            if arg.len() > MAX_CMD_ARG_LEN || arg.bytes().any(|b| b == 0) {
                return Err(TopicError::ArgTooLong);
            }
        }
        let timeout_ms = self.timeout_ms.unwrap_or(DEFAULT_CMD_TIMEOUT_MS);
        if timeout_ms == 0 || timeout_ms > MAX_CMD_TIMEOUT_MS {
            return Err(TopicError::InvalidTimeout);
        }
        Ok(timeout_ms)
    }
}

#[derive(Debug, Clone, Copy, Serialize, Deserialize, PartialEq, Eq)]
#[serde(rename_all = "lowercase")]
pub enum OutputStream {
    Stdout,
    Stderr,
}

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, Eq)]
pub struct CommandOutput {
    pub req_id: String,
    pub stream: OutputStream,
    pub data: String,
}

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, Eq)]
pub struct CommandResult {
    pub req_id: String,
    pub target: String,
    pub command: String,
    pub ok: bool,
    pub exit_code: Option<i32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub error: Option<String>,
    pub duration_ms: u64,
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn builds_command_and_existing_topics() {
        assert_eq!(cmd_exec_topic("local").unwrap(), "aircraft/cmd/exec/local");
        assert_eq!(
            cmd_output_topic("req-123").unwrap(),
            "aircraft/cmd/output/req-123"
        );
        assert_eq!(
            cmd_result_topic("req-123").unwrap(),
            "aircraft/cmd/result/req-123"
        );
        assert_eq!(
            uci_cmd_topic("system", "system:system:@0").unwrap(),
            "aircraft/uci/cmd/system/system:system:@0"
        );
        assert_eq!(
            health_topic("cmd-runner").unwrap(),
            "aircraft/system/health/cmd-runner"
        );
        assert_eq!(
            parse_cmd_exec_target("aircraft/cmd/exec/pi-1"),
            Some("pi-1")
        );
        assert_eq!(parse_cmd_exec_target("aircraft/cmd/exec/a/b"), None);
        assert_eq!(
            logs_request_topic("local").unwrap(),
            "aircraft/logs/request/local"
        );
        assert_eq!(
            logs_ready_topic("log-1").unwrap(),
            "aircraft/logs/ready/log-1"
        );
        assert_eq!(
            parse_logs_request_target("aircraft/logs/request/pi-1"),
            Some("pi-1")
        );
        assert_eq!(parse_logs_request_target("aircraft/logs/request/+"), None);
    }

    #[test]
    fn rejects_wildcard_and_traversal_segments() {
        assert!(cmd_exec_topic("+").is_err());
        assert!(cmd_exec_topic("#").is_err());
        assert!(cmd_exec_topic("../evil").is_err());
        assert!(cmd_result_topic("a/b").is_err());
        assert!(health_topic("").is_err());
    }

    #[test]
    fn validates_command_requests() {
        let ok = CommandRequest {
            req_id: "r1".into(),
            command: "uname".into(),
            args: vec!["-a".into()],
            timeout_ms: Some(5000),
        };
        assert_eq!(ok.validate().unwrap(), 5000);

        let path_cmd = CommandRequest {
            req_id: "r2".into(),
            command: "/bin/sh".into(),
            args: vec![],
            timeout_ms: None,
        };
        assert_eq!(path_cmd.validate().unwrap_err(), TopicError::InvalidCommand);

        let bad_timeout = CommandRequest {
            req_id: "r3".into(),
            command: "date".into(),
            args: vec![],
            timeout_ms: Some(MAX_CMD_TIMEOUT_MS + 1),
        };
        assert_eq!(
            bad_timeout.validate().unwrap_err(),
            TopicError::InvalidTimeout
        );
    }
}
