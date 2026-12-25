use crate::model::{UciPackage, UciSection};
use indexmap::IndexMap;
use uuid::Uuid;

/// Tokenize a single UCI line respecting single and double quotes and `#` comments.
fn tokenize_line(line: &str) -> Vec<String> {
    let mut tokens = Vec::new();
    let mut current = String::new();
    let mut in_single = false;
    let mut in_double = false;
    let mut escaped = false;
    let mut has_token = false;

    for ch in line.chars() {
        if escaped {
            current.push(ch);
            escaped = false;
            has_token = true;
            continue;
        }
        if ch == '\\' && !in_single {
            escaped = true;
            has_token = true;
            continue;
        }
        if ch == '\'' && !in_double {
            in_single = !in_single;
            has_token = true;
            continue;
        }
        if ch == '"' && !in_single {
            in_double = !in_double;
            has_token = true;
            continue;
        }
        if ch == '#' && !in_single && !in_double {
            break;
        }
        if ch.is_whitespace() && !in_single && !in_double {
            if has_token {
                tokens.push(std::mem::take(&mut current));
                has_token = false;
            }
        } else {
            current.push(ch);
            has_token = true;
        }
    }

    if has_token {
        tokens.push(current);
    }

    tokens
}

/// Escape a value for UCI single-quoted output.
fn quote_uci(val: &str) -> String {
    let escaped = val.replace('\'', "'\\''");
    format!("'{escaped}'")
}

/// Parse an OpenWrt UCI file into a `UciPackage`.
pub fn parse_uci(package_name: &str, content: &str) -> UciPackage {
    let mut sections: Vec<UciSection> = Vec::new();
    let mut current: Option<UciSection> = None;

    for raw_line in content.lines() {
        let trimmed = raw_line.trim();
        if trimmed.is_empty() || trimmed.starts_with('#') {
            continue;
        }

        let tokens = tokenize_line(trimmed);
        if tokens.is_empty() {
            continue;
        }

        match tokens[0].as_str() {
            "config" if tokens.len() >= 2 => {
                if let Some(sec) = current.take() {
                    sections.push(sec);
                }
                let section_type = tokens[1].clone();
                let name = tokens.get(2).cloned();
                current = Some(UciSection {
                    section_type,
                    name,
                    uuid: String::new(),
                    options: IndexMap::new(),
                    lists: IndexMap::new(),
                });
            }
            "option" if tokens.len() >= 3 => {
                if let Some(sec) = current.as_mut() {
                    let key = tokens[1].clone();
                    let val = tokens[2..].join(" ");
                    if key == "uuid" {
                        sec.uuid = val;
                    } else {
                        sec.options.insert(key, val);
                    }
                }
            }
            "list" if tokens.len() >= 3 => {
                if let Some(sec) = current.as_mut() {
                    let key = tokens[1].clone();
                    let val = tokens[2..].join(" ");
                    sec.lists.entry(key).or_default().push(val);
                }
            }
            _ => {}
        }
    }

    if let Some(sec) = current.take() {
        sections.push(sec);
    }

    for sec in &mut sections {
        if sec.uuid.is_empty() {
            sec.uuid = Uuid::new_v4().to_string();
        }
    }

    UciPackage {
        name: package_name.to_string(),
        sections,
    }
}

/// Serialize a `UciPackage` back to valid OpenWrt UCI syntax.
pub fn serialize_uci(pkg: &UciPackage) -> String {
    let mut out = String::new();

    for (idx, sec) in pkg.sections.iter().enumerate() {
        if idx > 0 {
            out.push('\n');
        }
        match &sec.name {
            Some(name) if !name.is_empty() => {
                out.push_str(&format!(
                    "config {} {}\n",
                    sec.section_type,
                    quote_uci(name)
                ));
            }
            _ => {
                out.push_str(&format!("config {}\n", sec.section_type));
            }
        }

        out.push_str(&format!("\toption uuid {}\n", quote_uci(&sec.uuid)));

        for (k, v) in &sec.options {
            out.push_str(&format!("\toption {} {}\n", k, quote_uci(v)));
        }

        for (k, vals) in &sec.lists {
            for v in vals {
                out.push_str(&format!("\tlist {} {}\n", k, quote_uci(v)));
            }
        }
    }

    out
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn round_trip_uci_with_spaces_and_lists() {
        let input = r#"
# Aircraft lighting & network test
config interface 'lan'
	option uuid 'c3903cc8-ca2d-411b-ae07-ad88d2be6e0c'
	option ifname 'eth0'
	option description 'Main Cabin LAN'
	list dns '8.8.8.8'
	list dns '8.8.4.4'
"#;
        let parsed = parse_uci("network", input);
        assert_eq!(parsed.sections.len(), 1);
        let sec = &parsed.sections[0];
        assert_eq!(sec.section_type, "interface");
        assert_eq!(sec.name.as_deref(), Some("lan"));
        assert_eq!(sec.uuid, "c3903cc8-ca2d-411b-ae07-ad88d2be6e0c");
        assert_eq!(
            sec.options.get("description").map(String::as_str),
            Some("Main Cabin LAN")
        );
        assert_eq!(
            sec.lists.get("dns"),
            Some(&vec!["8.8.8.8".to_string(), "8.8.4.4".to_string()])
        );

        let serialized = serialize_uci(&parsed);
        let reparsed = parse_uci("network", &serialized);
        assert_eq!(parsed, reparsed);
    }
}
