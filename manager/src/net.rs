use anyhow::{Context, Result, bail};
use reqwest::blocking::Client;
use reqwest::{StatusCode, header};
use std::fmt;
use std::fs::{self, OpenOptions};
use std::io::{Read, Write};
use std::path::Path;
use std::thread::sleep;
use std::time::Duration;
use winreg::RegKey;
use winreg::enums::HKEY_CURRENT_USER;

const ATTEMPTS: u32 = 3;

#[derive(Clone, Debug, PartialEq)]
pub enum Route {
    Proxy { source: &'static str, url: String },
    Direct,
}

impl fmt::Display for Route {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        match self {
            Route::Proxy { source, url } => write!(f, "через прокси {url} ({source})"),
            Route::Direct => write!(f, "напрямую"),
        }
    }
}

pub fn detect_route(manual: Option<&str>) -> Route {
    let found = manual
        .filter(|p| !p.trim().is_empty())
        .map(|p| ("настройки", p.trim().to_owned()))
        .or_else(|| env_proxy().map(|p| ("HTTPS_PROXY", p)))
        .or_else(|| system_proxy().map(|p| ("системный", p)));
    match found {
        Some((source, raw)) => Route::Proxy { source, url: with_scheme(&raw, "http") },
        None => Route::Direct,
    }
}

fn env_proxy() -> Option<String> {
    ["HTTPS_PROXY", "https_proxy", "ALL_PROXY", "all_proxy"]
        .iter()
        .find_map(|k| std::env::var(k).ok().filter(|v| !v.is_empty()))
}

fn system_proxy() -> Option<String> {
    let key = RegKey::predef(HKEY_CURRENT_USER)
        .open_subkey(r"Software\Microsoft\Windows\CurrentVersion\Internet Settings")
        .ok()?;
    let enabled: u32 = key.get_value("ProxyEnable").ok()?;
    if enabled == 0 {
        return None;
    }
    let server: String = key.get_value("ProxyServer").ok()?;
    parse_system_proxy(&server)
}

/// WinINET format: `host:port` or `http=host:port;https=host:port;socks=host:port`.
fn parse_system_proxy(server: &str) -> Option<String> {
    let server = server.trim();
    if server.is_empty() {
        return None;
    }
    if !server.contains('=') {
        return Some(with_scheme(server, "http"));
    }
    let entries: Vec<(&str, &str)> = server.split(';').filter_map(|e| e.split_once('=')).collect();
    ["https", "http", "socks"].iter().find_map(|want| {
        let (_, addr) = entries.iter().find(|(k, _)| k.trim().eq_ignore_ascii_case(want))?;
        Some(with_scheme(addr.trim(), if *want == "socks" { "socks5" } else { "http" }))
    })
}

fn with_scheme(addr: &str, scheme: &str) -> String {
    if addr.contains("://") {
        addr.to_owned()
    } else {
        format!("{scheme}://{addr}")
    }
}

pub struct Net {
    client: Client,
    pub route: Route,
}

impl Net {
    pub fn new(route: Route) -> Result<Self> {
        let builder = Client::builder()
            .http1_only()
            .connect_timeout(Duration::from_secs(10))
            .timeout(Duration::from_secs(30))
            .user_agent(concat!("gmode/", env!("CARGO_PKG_VERSION")));
        let builder = match &route {
            Route::Proxy { url, .. } => {
                builder.proxy(reqwest::Proxy::all(url).with_context(|| format!("неверный прокси {url}"))?)
            }
            Route::Direct => builder.no_proxy(),
        };
        Ok(Self { client: builder.build()?, route })
    }

    pub fn get_bytes(&self, url: &str) -> Result<Vec<u8>> {
        retry(url, || Ok(self.client.get(url).send()?.error_for_status()?.bytes()?.to_vec()))
    }

    /// Downloads into `part`, resuming from its current size after a dropped connection.
    pub fn download(&self, url: &str, part: &Path, mut progress: impl FnMut(u64, Option<u64>)) -> Result<()> {
        retry(url, || {
            let have = fs::metadata(part).map(|m| m.len()).unwrap_or(0);
            let mut req = self.client.get(url);
            if have > 0 {
                req = req.header(header::RANGE, format!("bytes={have}-"));
            }
            let resp = req.send()?;
            if resp.status() == StatusCode::RANGE_NOT_SATISFIABLE {
                return Ok(());
            }
            let mut resp = resp.error_for_status()?;
            let resumed = resp.status() == StatusCode::PARTIAL_CONTENT;
            let mut done = if resumed { have } else { 0 };
            let total = resp.content_length().map(|n| n + done);
            let mut file = OpenOptions::new()
                .create(true)
                .write(true)
                .append(resumed)
                .truncate(!resumed)
                .open(part)?;
            let mut buf = vec![0u8; 64 * 1024];
            loop {
                let n = resp.read(&mut buf)?;
                if n == 0 {
                    break;
                }
                file.write_all(&buf[..n])?;
                done += n as u64;
                progress(done, total);
            }
            if let Some(total) = total
                && done < total
            {
                bail!("оборвалось на {done} из {total} байт");
            }
            Ok(())
        })
    }
}

fn retry<T>(what: &str, mut f: impl FnMut() -> Result<T>) -> Result<T> {
    let mut attempt = 1;
    loop {
        match f() {
            Ok(v) => return Ok(v),
            Err(e) if attempt < ATTEMPTS && is_transient(&e) => {
                sleep(Duration::from_secs(2 * attempt as u64));
                attempt += 1;
            }
            Err(e) => return Err(e.context(format!("{what} (попыток: {attempt})"))),
        }
    }
}

fn is_transient(e: &anyhow::Error) -> bool {
    match e.downcast_ref::<reqwest::Error>().and_then(|e| e.status()) {
        Some(s) => s.is_server_error() || s == StatusCode::TOO_MANY_REQUESTS,
        None => true,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn system_proxy_formats() {
        assert_eq!(parse_system_proxy("127.0.0.1:12334").as_deref(), Some("http://127.0.0.1:12334"));
        assert_eq!(
            parse_system_proxy("http=1.1.1.1:80;https=2.2.2.2:443").as_deref(),
            Some("http://2.2.2.2:443")
        );
        assert_eq!(parse_system_proxy("socks=127.0.0.1:1080").as_deref(), Some("socks5://127.0.0.1:1080"));
        assert_eq!(parse_system_proxy("  "), None);
    }

    #[test]
    fn manual_proxy_wins() {
        let route = detect_route(Some("socks5://10.0.0.1:1080"));
        assert_eq!(route, Route::Proxy { source: "настройки", url: "socks5://10.0.0.1:1080".into() });
    }
}
