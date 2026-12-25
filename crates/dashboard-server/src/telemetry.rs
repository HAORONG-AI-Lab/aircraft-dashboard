use crate::models::SystemStats;
use indexmap::IndexMap;
use std::fs;
use std::process::Command;

/// Collect Raspberry Pi / OpenWrt hardware telemetry via Linux sysfs/procfs and `ubus`,
/// with graceful fallback on macOS dev machines.
pub fn collect_system_stats(
    openwrt_mode: bool,
    mqtt_connected: bool,
    services: IndexMap<String, String>,
) -> SystemStats {
    let hostname = read_hostname();
    let platform = format!("{}-{}", std::env::consts::OS, std::env::consts::ARCH);
    let cpu_temp_c = read_cpu_temp();
    let load_1m = read_load_1m();
    let (mem_total_mb, mem_used_mb, uptime_secs) = if openwrt_mode {
        read_openwrt_ubus_system().unwrap_or_else(|| {
            let (t, u) = read_proc_meminfo();
            (t, u, read_proc_uptime())
        })
    } else {
        let (t, u) = read_proc_meminfo();
        (t, u, read_proc_uptime())
    };

    SystemStats {
        hostname,
        platform,
        openwrt_mode,
        cpu_temp_c,
        load_1m,
        mem_total_mb,
        mem_used_mb,
        uptime_secs,
        mqtt_connected,
        services,
    }
}

fn read_hostname() -> String {
    if let Ok(s) = fs::read_to_string("/proc/sys/kernel/hostname") {
        let trimmed = s.trim();
        if !trimmed.is_empty() {
            return trimmed.to_string();
        }
    }
    Command::new("hostname")
        .output()
        .ok()
        .and_then(|o| String::from_utf8(o.stdout).ok())
        .map(|s| s.trim().to_string())
        .filter(|s| !s.is_empty())
        .unwrap_or_else(|| "aircraft-pi4b".to_string())
}

fn read_cpu_temp() -> Option<f64> {
    let raw = fs::read_to_string("/sys/class/thermal/thermal_zone0/temp").ok()?;
    let milli: f64 = raw.trim().parse().ok()?;
    Some((milli / 1000.0 * 10.0).round() / 10.0)
}

fn read_load_1m() -> f64 {
    if let Ok(raw) = fs::read_to_string("/proc/loadavg") {
        if let Some(first) = raw.split_whitespace().next() {
            if let Ok(v) = first.parse::<f64>() {
                return (v * 100.0).round() / 100.0;
            }
        }
    }
    0.15
}

fn read_proc_uptime() -> u64 {
    if let Ok(raw) = fs::read_to_string("/proc/uptime") {
        if let Some(first) = raw.split_whitespace().next() {
            if let Ok(v) = first.parse::<f64>() {
                return v as u64;
            }
        }
    }
    0
}

fn read_proc_meminfo() -> (u64, u64) {
    let Ok(raw) = fs::read_to_string("/proc/meminfo") else {
        return (4096, 512);
    };
    let mut total_kb = 0u64;
    let mut avail_kb = 0u64;
    for line in raw.lines() {
        if let Some(rest) = line.strip_prefix("MemTotal:") {
            total_kb = rest
                .split_whitespace()
                .next()
                .and_then(|s| s.parse().ok())
                .unwrap_or(0);
        } else if let Some(rest) = line.strip_prefix("MemAvailable:") {
            avail_kb = rest
                .split_whitespace()
                .next()
                .and_then(|s| s.parse().ok())
                .unwrap_or(0);
        }
    }
    let total_mb = total_kb / 1024;
    let used_mb = total_kb.saturating_sub(avail_kb) / 1024;
    (total_mb, used_mb)
}

/// Query OpenWrt `ubus call system info` for native router/Pi memory and uptime telemetry.
fn read_openwrt_ubus_system() -> Option<(u64, u64, u64)> {
    let output = Command::new("ubus")
        .args(["call", "system", "info"])
        .output()
        .ok()?;
    if !output.status.success() {
        return None;
    }
    let v: serde_json::Value = serde_json::from_slice(&output.stdout).ok()?;
    let uptime = v.get("uptime")?.as_u64()?;
    let mem = v.get("memory")?;
    let total = mem.get("total")?.as_u64()? / (1024 * 1024);
    let avail = mem
        .get("available")
        .or_else(|| mem.get("free"))
        .and_then(|x| x.as_u64())?
        / (1024 * 1024);
    Some((total, total.saturating_sub(avail), uptime))
}
