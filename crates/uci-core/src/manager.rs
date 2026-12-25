use crate::model::{UciPackage, UciSection};
use crate::parser::{parse_uci, serialize_uci};
use chrono::Utc;
use indexmap::IndexMap;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;
use thiserror::Error;
use tracing::{info, warn};

#[derive(Debug, Error)]
pub enum UciError {
    #[error("invalid package name: {0}")]
    InvalidPackageName(String),
    #[error("package not found: {0}")]
    PackageNotFound(String),
    #[error("section not found: {0}")]
    SectionNotFound(String),
    #[error("io error: {0}")]
    Io(#[from] std::io::Error),
}

/// System packages that trigger `reload_config` when running on OpenWrt.
const OPENWRT_SYSTEM_PACKAGES: &[&str] = &["system", "network", "wireless", "firewall"];

#[derive(Debug, Clone)]
pub struct UciManager {
    config_dir: PathBuf,
    backup_dir: PathBuf,
    openwrt_mode: bool,
}

impl UciManager {
    pub fn new(
        config_dir: impl Into<PathBuf>,
        backup_dir: impl Into<PathBuf>,
        openwrt_mode: bool,
    ) -> Self {
        Self {
            config_dir: config_dir.into(),
            backup_dir: backup_dir.into(),
            openwrt_mode,
        }
    }

    pub fn config_dir(&self) -> &Path {
        &self.config_dir
    }

    pub fn is_openwrt_mode(&self) -> bool {
        self.openwrt_mode
    }

    fn validate_package_name(name: &str) -> Result<(), UciError> {
        if name.is_empty()
            || !name
                .chars()
                .all(|c| c.is_ascii_alphanumeric() || c == '_' || c == '-')
        {
            return Err(UciError::InvalidPackageName(name.to_string()));
        }
        Ok(())
    }

    fn package_path(&self, package: &str) -> Result<PathBuf, UciError> {
        Self::validate_package_name(package)?;
        Ok(self.config_dir.join(package))
    }

    /// List all readable UCI package names in `config_dir`.
    pub fn list_packages(&self) -> Result<Vec<String>, UciError> {
        let mut names = Vec::new();
        if !self.config_dir.exists() {
            return Ok(names);
        }
        for entry in fs::read_dir(&self.config_dir)? {
            let entry = entry?;
            let path = entry.path();
            if path.is_file() {
                if let Some(name) = path.file_name().and_then(|s| s.to_str()) {
                    if !name.starts_with('.') && Self::validate_package_name(name).is_ok() {
                        names.push(name.to_string());
                    }
                }
            }
        }
        names.sort();
        Ok(names)
    }

    /// Load a single UCI package from disk.
    pub fn load_package(&self, package: &str) -> Result<UciPackage, UciError> {
        let path = self.package_path(package)?;
        if !path.exists() {
            return Err(UciError::PackageNotFound(package.to_string()));
        }
        let content = fs::read_to_string(&path)?;
        Ok(parse_uci(package, &content))
    }

    /// Load all UCI packages in `config_dir`.
    pub fn load_all(&self) -> Result<IndexMap<String, UciPackage>, UciError> {
        let mut map = IndexMap::new();
        for name in self.list_packages()? {
            if let Ok(pkg) = self.load_package(&name) {
                map.insert(name, pkg);
            }
        }
        Ok(map)
    }

    /// Save a package with timestamped backup and atomic rename.
    pub fn save_package(&self, pkg: &UciPackage) -> Result<(), UciError> {
        let path = self.package_path(&pkg.name)?;
        fs::create_dir_all(&self.config_dir)?;

        if path.exists() {
            fs::create_dir_all(&self.backup_dir)?;
            let ts = Utc::now().format("%Y%m%dT%H%M%S%.3fZ");
            let backup_path = self.backup_dir.join(format!("{}.{}.bak", pkg.name, ts));
            fs::copy(&path, &backup_path)?;
        }

        let serialized = serialize_uci(pkg);
        let tmp_path = self.config_dir.join(format!(".{}.tmp", pkg.name));
        fs::write(&tmp_path, serialized)?;
        fs::rename(&tmp_path, &path)?;

        if self.openwrt_mode && OPENWRT_SYSTEM_PACKAGES.contains(&pkg.name.as_str()) {
            self.apply_openwrt_reload(&pkg.name);
        }

        Ok(())
    }

    /// Upsert options/lists on a section matched by UUID or name.
    pub fn update_section(
        &self,
        package: &str,
        section_id: &str,
        options: IndexMap<String, String>,
        lists: Option<IndexMap<String, Vec<String>>>,
    ) -> Result<UciSection, UciError> {
        let mut pkg = self.load_package(package)?;
        let sec = pkg
            .sections
            .iter_mut()
            .find(|s| s.uuid == section_id || s.name.as_deref() == Some(section_id))
            .ok_or_else(|| UciError::SectionNotFound(section_id.to_string()))?;

        for (k, v) in options {
            if k != "uuid" {
                sec.options.insert(k, v);
            }
        }
        if let Some(new_lists) = lists {
            for (k, v) in new_lists {
                sec.lists.insert(k, v);
            }
        }

        let updated = sec.clone();
        self.save_package(&pkg)?;
        Ok(updated)
    }

    /// Add a new section to a package (creates package if missing).
    pub fn add_section(
        &self,
        package: &str,
        section_type: String,
        name: Option<String>,
        options: IndexMap<String, String>,
        lists: IndexMap<String, Vec<String>>,
    ) -> Result<UciSection, UciError> {
        let mut pkg = match self.load_package(package) {
            Ok(p) => p,
            Err(UciError::PackageNotFound(_)) => UciPackage::new(package),
            Err(e) => return Err(e),
        };

        let mut sec = UciSection::new(section_type, name);
        for (k, v) in options {
            if k != "uuid" {
                sec.options.insert(k, v);
            }
        }
        sec.lists = lists;
        let created = sec.clone();
        pkg.sections.push(sec);
        self.save_package(&pkg)?;
        Ok(created)
    }

    /// Delete a section by UUID or name.
    pub fn delete_section(&self, package: &str, section_id: &str) -> Result<(), UciError> {
        let mut pkg = self.load_package(package)?;
        let orig_len = pkg.sections.len();
        pkg.sections
            .retain(|s| s.uuid != section_id && s.name.as_deref() != Some(section_id));
        if pkg.sections.len() == orig_len {
            return Err(UciError::SectionNotFound(section_id.to_string()));
        }
        self.save_package(&pkg)?;
        Ok(())
    }

    fn apply_openwrt_reload(&self, package: &str) {
        info!(package, "Triggering OpenWrt reload_config");
        match Command::new("reload_config").status() {
            Ok(status) if status.success() => {
                info!(package, "OpenWrt reload_config succeeded");
            }
            Ok(status) => {
                warn!(package, code = ?status.code(), "OpenWrt reload_config exited non-zero");
            }
            Err(err) => {
                warn!(package, %err, "Failed to invoke OpenWrt reload_config");
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn manager_crud_and_backup() {
        let tmp = std::env::temp_dir().join(format!("uci_test_{}", uuid::Uuid::new_v4()));
        let cfg = tmp.join("uci");
        let bak = tmp.join("bak");
        let mgr = UciManager::new(&cfg, &bak, false);

        let mut opts = IndexMap::new();
        opts.insert("enabled".into(), "1".into());
        opts.insert("brightness".into(), "80".into());

        let created = mgr
            .add_section(
                "lights",
                "controls".into(),
                Some("cockpit".into()),
                opts,
                IndexMap::new(),
            )
            .unwrap();
        assert_eq!(created.name.as_deref(), Some("cockpit"));

        let mut patch = IndexMap::new();
        patch.insert("brightness".into(), "45".into());
        let updated = mgr
            .update_section("lights", &created.uuid, patch, None)
            .unwrap();
        assert_eq!(
            updated.options.get("brightness").map(String::as_str),
            Some("45")
        );

        // Backup should exist after update
        assert!(bak.exists());
        assert_eq!(fs::read_dir(&bak).unwrap().count(), 1);

        mgr.delete_section("lights", &created.uuid).unwrap();
        let pkg = mgr.load_package("lights").unwrap();
        assert!(pkg.sections.is_empty());

        let _ = fs::remove_dir_all(&tmp);
    }
}
