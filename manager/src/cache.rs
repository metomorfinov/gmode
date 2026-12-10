use crate::config::data_dir;
use crate::net::Net;
use anyhow::Result;
use sha2::{Digest, Sha256};
use std::fs;
use std::path::PathBuf;
use std::time::{Duration, SystemTime};

pub struct Cache {
    dir: PathBuf,
}

impl Cache {
    pub fn new() -> Self {
        Self { dir: data_dir().join("cache") }
    }

    /// Fresh copy on disk means no network at all; a failed request falls back to a stale copy.
    /// `max_age: None` keeps the copy forever.
    pub fn fetch(&self, net: &Net, url: &str, max_age: Option<Duration>) -> Result<Vec<u8>> {
        let path = self.dir.join(sha256_hex(url.as_bytes()));
        let age = fs::metadata(&path)
            .and_then(|m| m.modified())
            .ok()
            .and_then(|t| SystemTime::now().duration_since(t).ok());
        if let Some(age) = age
            && max_age.is_none_or(|max| age < max)
            && let Ok(bytes) = fs::read(&path)
        {
            return Ok(bytes);
        }
        match net.get_bytes(url) {
            Ok(bytes) => {
                // Best effort: a cache that cannot be written must not break the request.
                let _ = fs::create_dir_all(&self.dir).and_then(|()| fs::write(&path, &bytes));
                Ok(bytes)
            }
            Err(e) => fs::read(&path).map_err(|_| e),
        }
    }
}

pub fn sha256_hex(data: &[u8]) -> String {
    Sha256::digest(data).iter().map(|b| format!("{b:02x}")).collect()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn sha256_known_value() {
        assert_eq!(
            sha256_hex(b"abc"),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
        );
    }
}
