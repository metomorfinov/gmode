use crate::cache::Cache;
use crate::game::Versions;
use crate::net::Net;
use anyhow::{Context, Result};
use reqwest::Url;
use serde::Deserialize;
use serde::de::DeserializeOwned;
use std::time::Duration;

const API: &str = "https://api.geode-sdk.org/v1";
const PAGE_TTL: Duration = Duration::from_secs(600);
pub const PER_PAGE: u32 = 30;

#[derive(Deserialize)]
struct Envelope<T> {
    payload: T,
}

#[derive(Clone, Deserialize)]
pub struct Page {
    pub data: Vec<ModEntry>,
    pub count: u32,
}

#[derive(Clone, Deserialize)]
pub struct ModEntry {
    pub id: String,
    pub download_count: u64,
    pub developers: Vec<Developer>,
    pub versions: Vec<Version>,
}

#[derive(Clone, Deserialize)]
pub struct Developer {
    pub display_name: String,
}

#[derive(Clone, Deserialize)]
pub struct Version {
    pub mod_id: String,
    pub name: String,
    pub description: Option<String>,
    pub version: String,
    pub download_link: String,
    pub hash: String,
    #[serde(default)]
    pub dependencies: Vec<Dependency>,
}

#[derive(Clone, Deserialize)]
pub struct Dependency {
    pub mod_id: String,
    pub version: String,
    pub required: bool,
}

#[derive(Clone, Copy, PartialEq)]
pub enum Sort {
    Downloads,
    RecentlyUpdated,
    RecentlyPublished,
}

impl Sort {
    fn as_query(self) -> &'static str {
        match self {
            Sort::Downloads => "downloads",
            Sort::RecentlyUpdated => "recently_updated",
            Sort::RecentlyPublished => "recently_published",
        }
    }
}

pub struct Index {
    pub net: Net,
    cache: Cache,
    versions: Versions,
}

impl Index {
    pub fn new(net: Net, cache: Cache, versions: Versions) -> Self {
        Self { net, cache, versions }
    }

    pub fn versions(&self) -> &Versions {
        &self.versions
    }

    pub fn search(&self, query: &str, sort: Sort, page: u32) -> Result<Page> {
        let page = page.to_string();
        let per_page = PER_PAGE.to_string();
        let mut params = self.game_params();
        params.extend([("sort", sort.as_query()), ("page", &page), ("per_page", &per_page)]);
        if !query.trim().is_empty() {
            params.push(("query", query.trim()));
        }
        let url = Url::parse_with_params(&format!("{API}/mods"), &params)?;
        parse(&self.cache.fetch(&self.net, url.as_str(), Some(PAGE_TTL))?)
    }

    pub fn latest(&self, id: &str) -> Result<Version> {
        let url = Url::parse_with_params(&format!("{API}/mods/{id}/versions/latest"), &self.game_params())?;
        parse(&self.net.get_bytes(url.as_str())?)
    }

    pub fn exact(&self, id: &str, version: &str) -> Result<Version> {
        parse(&self.net.get_bytes(&format!("{API}/mods/{id}/versions/{version}"))?)
    }

    pub fn logo(&self, id: &str) -> Result<Vec<u8>> {
        self.cache.fetch(&self.net, &format!("{API}/mods/{id}/logo"), None)
    }

    fn game_params(&self) -> Vec<(&str, &str)> {
        vec![("gd", &self.versions.gd), ("geode", &self.versions.geode), ("platforms", "win")]
    }
}

fn parse<T: DeserializeOwned>(bytes: &[u8]) -> Result<T> {
    let envelope: Envelope<T> = serde_json::from_slice(bytes).context("неожиданный ответ сервера Geode")?;
    Ok(envelope.payload)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_mods_page() {
        let page: Page = parse(include_bytes!("../testdata/mods_page.json")).expect("page");
        assert_eq!(page.data.len(), 2);
        assert_eq!(page.data[0].id, "geode.node-ids");
        assert!(!page.data[0].versions[0].hash.is_empty());
    }

    #[test]
    fn parses_version_with_dependencies() {
        let v: Version = parse(include_bytes!("../testdata/version.json")).expect("version");
        assert_eq!(v.mod_id, "hiimjustin000.integrated_demonlist");
        let dep = &v.dependencies[0];
        assert_eq!((dep.mod_id.as_str(), dep.version.as_str(), dep.required), ("geode.node-ids", "=1.24.1", true));
    }
}
