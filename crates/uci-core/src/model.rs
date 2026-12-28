use indexmap::IndexMap;
use serde::{Deserialize, Serialize};
use ts_rs::TS;
use uuid::Uuid;

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, Eq, TS)]
#[ts(export, export_to = "../../../contracts/")]
pub struct UciSection {
    /// Section type (e.g., "controls", "interface", "song")
    pub section_type: String,
    /// Optional section name (e.g., "cockpit", "lan")
    pub name: Option<String>,
    /// Persistent UUID for tracking this section across updates
    pub uuid: String,
    /// Scalar options (option <key> <value>)
    #[serde(default)]
    pub options: IndexMap<String, String>,
    /// List options (list <key> <value>)
    #[serde(default)]
    pub lists: IndexMap<String, Vec<String>>,
}

impl UciSection {
    pub fn new(section_type: impl Into<String>, name: Option<String>) -> Self {
        Self {
            section_type: section_type.into(),
            name,
            uuid: Uuid::new_v4().to_string(),
            options: IndexMap::new(),
            lists: IndexMap::new(),
        }
    }

    pub fn display_name(&self) -> String {
        self.name
            .clone()
            .unwrap_or_else(|| format!("@{}[{}]", self.section_type, &self.uuid[..8]))
    }
}

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, Eq, TS)]
#[ts(export, export_to = "../../../contracts/")]
pub struct UciPackage {
    pub name: String,
    #[serde(default)]
    pub version: u64,
    pub sections: Vec<UciSection>,
}

impl UciPackage {
    pub fn new(name: impl Into<String>) -> Self {
        Self {
            name: name.into(),
            version: 0,
            sections: Vec::new(),
        }
    }

    pub fn find_by_uuid(&self, uuid: &str) -> Option<&UciSection> {
        self.sections.iter().find(|s| s.uuid == uuid)
    }

    pub fn find_by_uuid_mut(&mut self, uuid: &str) -> Option<&mut UciSection> {
        self.sections.iter_mut().find(|s| s.uuid == uuid)
    }

    pub fn find_by_name(&self, name: &str) -> Option<&UciSection> {
        self.sections
            .iter()
            .find(|s| s.name.as_deref() == Some(name))
    }
}
