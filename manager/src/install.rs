use crate::cache::sha256_hex;
use crate::game;
use crate::index::{Index, Version};
use anyhow::{Context, Result, bail};
use serde::Deserialize;
use std::collections::HashSet;
use std::fs;
use std::path::{Path, PathBuf};

/// Mod name, bytes done, total bytes.
pub type Progress<'a> = &'a mut dyn FnMut(&str, u64, Option<u64>);

pub struct Installed {
    pub id: String,
    pub version: Option<String>,
}

fn mods_dir(gd: &Path) -> PathBuf {
    gd.join(r"geode\mods")
}

fn mod_file(gd: &Path, id: &str) -> PathBuf {
    mods_dir(gd).join(format!("{id}.geode"))
}

pub fn installed(gd: &Path) -> Result<Vec<Installed>> {
    let dir = mods_dir(gd);
    if !dir.is_dir() {
        return Ok(Vec::new());
    }
    let mut list = Vec::new();
    for entry in fs::read_dir(&dir)? {
        let path = entry?.path();
        if path.extension().is_some_and(|e| e == "geode")
            && let Some(id) = path.file_stem().map(|s| s.to_string_lossy().into_owned())
        {
            let version = unpacked_version(gd, &id);
            list.push(Installed { id, version });
        }
    }
    list.sort_by(|a, b| a.id.cmp(&b.id));
    Ok(list)
}

/// Version Geode unpacked on the last game start; stale until the game runs again.
fn unpacked_version(gd: &Path, id: &str) -> Option<String> {
    #[derive(Deserialize)]
    struct ModJson {
        version: String,
    }
    let bytes = fs::read(gd.join(r"geode\unzipped").join(id).join("mod.json")).ok()?;
    let json: ModJson = serde_json::from_slice(&bytes).ok()?;
    Some(json.version.trim_start_matches('v').to_owned())
}

pub fn is_installed(gd: &Path, id: &str) -> bool {
    mod_file(gd, id).is_file()
}

/// Compares the file on disk with the index hash, so it is right even before the game unpacks it.
pub fn is_outdated(gd: &Path, latest: &Version) -> Result<bool> {
    let bytes = fs::read(mod_file(gd, &latest.mod_id))?;
    Ok(!sha256_hex(&bytes).eq_ignore_ascii_case(&latest.hash))
}

/// Installs or updates a mod with its required dependencies. Returns installed mod names.
pub fn install(index: &Index, gd: &Path, id: &str, progress: Progress) -> Result<Vec<String>> {
    ensure_game_closed()?;
    let mut seen = HashSet::new();
    let mut names = Vec::new();
    install_with_deps(index, gd, index.latest(id)?, &mut seen, &mut names, progress)?;
    Ok(names)
}

fn install_with_deps(
    index: &Index,
    gd: &Path,
    version: Version,
    seen: &mut HashSet<String>,
    names: &mut Vec<String>,
    progress: Progress,
) -> Result<()> {
    if !seen.insert(version.mod_id.clone()) {
        return Ok(());
    }
    for dep in version.dependencies.iter().filter(|d| d.required) {
        let pinned = exact_version(&dep.version);
        if is_installed(gd, &dep.mod_id) && pinned.is_none() {
            continue;
        }
        let target = match pinned {
            Some(v) => index.exact(&dep.mod_id, v)?,
            None => index.latest(&dep.mod_id)?,
        };
        if is_installed(gd, &dep.mod_id) && !is_outdated(gd, &target)? {
            continue;
        }
        install_with_deps(index, gd, target, seen, names, progress)?;
    }
    download_verified(index, gd, &version, progress)?;
    names.push(format!("{} {}", version.name, version.version));
    Ok(())
}

fn download_verified(index: &Index, gd: &Path, v: &Version, progress: Progress) -> Result<()> {
    let temp = gd.join(r"geode\temp\gmode");
    fs::create_dir_all(&temp)?;
    let part = temp.join(format!("{}-{}.part", v.mod_id, v.version));
    index
        .net
        .download(&v.download_link, &part, |done, total| progress(&v.name, done, total))
        .with_context(|| format!("не скачался {}", v.name))?;
    if !sha256_hex(&fs::read(&part)?).eq_ignore_ascii_case(&v.hash) {
        fs::remove_file(&part)?;
        bail!("{}: файл пришёл битым (хэш не совпал), попробуй ещё раз", v.name);
    }
    fs::create_dir_all(mods_dir(gd))?;
    fs::rename(&part, mod_file(gd, &v.mod_id))?;
    Ok(())
}

pub fn remove(gd: &Path, id: &str) -> Result<()> {
    ensure_game_closed()?;
    fs::remove_file(mod_file(gd, id)).with_context(|| format!("не удалить {id}"))
}

fn ensure_game_closed() -> Result<()> {
    if game::is_running() {
        bail!("Закрой Geometry Dash, пока она открыта, моды менять нельзя");
    }
    Ok(())
}

/// `=1.2.3` / `=v1.2.3` pins an exact version; anything else means "latest is fine".
fn exact_version(constraint: &str) -> Option<&str> {
    let rest = constraint.trim().strip_prefix('=')?;
    Some(rest.trim_start_matches('v'))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn exact_version_constraints() {
        assert_eq!(exact_version("=1.24.1"), Some("1.24.1"));
        assert_eq!(exact_version("=v1.24.1"), Some("1.24.1"));
        assert_eq!(exact_version(">=1.2.0"), None);
        assert_eq!(exact_version("v1.2.0"), None);
    }
}
