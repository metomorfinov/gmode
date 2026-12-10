use anyhow::{Context, Result};
use std::fs::{self, File};
use std::io::{BufRead, BufReader};
use std::os::windows::process::CommandExt;
use std::path::{Path, PathBuf};
use std::process::Command;
use winreg::RegKey;
use winreg::enums::HKEY_CURRENT_USER;

pub const EXE: &str = "GeometryDash.exe";
const CREATE_NO_WINDOW: u32 = 0x0800_0000;

pub struct Versions {
    pub geode: String,
    pub gd: String,
}

pub fn find_gd() -> Option<PathBuf> {
    let steam: String = RegKey::predef(HKEY_CURRENT_USER)
        .open_subkey(r"Software\Valve\Steam")
        .ok()?
        .get_value("SteamPath")
        .ok()?;
    let steam = PathBuf::from(steam);
    let vdf = fs::read_to_string(steam.join(r"steamapps\libraryfolders.vdf")).unwrap_or_default();
    std::iter::once(steam)
        .chain(library_paths(&vdf))
        .map(|lib| lib.join(r"steamapps\common\Geometry Dash"))
        .find(|dir| dir.join(EXE).is_file())
}

fn library_paths(vdf: &str) -> impl Iterator<Item = PathBuf> + '_ {
    vdf.lines().filter_map(|line| {
        let value = line.trim().strip_prefix("\"path\"")?.trim();
        let value = value.strip_prefix('"')?.strip_suffix('"')?;
        Some(PathBuf::from(value.replace(r"\\", r"\")))
    })
}

pub fn launch() -> Result<()> {
    Command::new("cmd")
        .args(["/C", "start", "", "steam://rungameid/322170"])
        .creation_flags(CREATE_NO_WINDOW)
        .spawn()?;
    Ok(())
}

pub fn is_running() -> bool {
    Command::new("tasklist")
        .args(["/FI", &format!("IMAGENAME eq {EXE}"), "/NH"])
        .creation_flags(CREATE_NO_WINDOW)
        .output()
        .is_ok_and(|o| String::from_utf8_lossy(&o.stdout).contains(EXE))
}

/// Reads GD and Geode versions from the newest Geode log.
pub fn versions(gd: &Path) -> Result<Versions> {
    let logs = gd.join(r"geode\logs");
    let newest = fs::read_dir(&logs)
        .with_context(|| format!("нет папки {}", logs.display()))?
        .filter_map(|e| e.ok())
        .filter_map(|e| Some((e.metadata().ok()?.modified().ok()?, e.path())))
        .max_by_key(|(time, _)| *time)
        .context("нет логов Geode, запусти игру с Geode хотя бы раз")?
        .1;
    BufReader::new(File::open(&newest)?)
        .lines()
        .take(20)
        .map_while(Result::ok)
        .find_map(|line| parse_versions(&line))
        .with_context(|| format!("в {} нет строки с версиями", newest.display()))
}

fn parse_versions(line: &str) -> Option<Versions> {
    let rest = line.split_once("Running Geode v")?.1;
    let (geode, rest) = rest.split_once(" in Geometry Dash v")?;
    let gd = rest.split_whitespace().next()?;
    Some(Versions { geode: geode.to_owned(), gd: gd.to_owned() })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_vdf_paths() {
        let vdf = "\"libraryfolders\"\n{\n\t\"0\"\n\t{\n\t\t\"path\"\t\t\"D:\\\\SteamLibrary\"\n\t}\n}";
        let paths: Vec<_> = library_paths(vdf).collect();
        assert_eq!(paths, vec![PathBuf::from(r"D:\SteamLibrary")]);
    }

    #[test]
    fn parses_log_versions() {
        let line = "18:28:19 INFO  [Main] [Geode]: Running Geode v6.1.0 in Geometry Dash v2.2091 on Windows";
        let v = parse_versions(line).expect("versions");
        assert_eq!((v.geode.as_str(), v.gd.as_str()), ("6.1.0", "2.2091"));
        assert!(parse_versions("Loader commit: 2c0cff1").is_none());
    }
}
