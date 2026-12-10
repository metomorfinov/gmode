#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

mod cache;
mod config;
mod game;
mod index;
mod install;
mod net;
mod ui;

use anyhow::{Context, Result};
use config::Config;
use index::{Index, Sort};
use std::path::PathBuf;
use std::time::Instant;

fn main() -> Result<()> {
    let args: Vec<String> = std::env::args().skip(1).collect();
    match args.as_slice() {
        [flag] if flag == "--check" => check(),
        [flag, id] if flag == "--install" => install_cli(id),
        _ => ui::run(),
    }
}

fn install_cli(id: &str) -> Result<()> {
    let (index, gd) = open(&Config::load())?;
    let names = install::install(&index, &gd, id, &mut |name, done, total| {
        eprint!("\r{name}: {} / {} КБ   ", done / 1024, total.map_or(0, |t| t / 1024));
    })?;
    eprintln!();
    println!("Установлено: {}", names.join(", "));
    Ok(())
}

fn open(config: &Config) -> Result<(Index, PathBuf)> {
    let net = net::Net::new(net::detect_route(config.proxy.as_deref()))?;
    let gd = config.gd_path.clone().or_else(game::find_gd).context("Geometry Dash не найдена")?;
    let versions = game::versions(&gd)?;
    Ok((Index::new(net, cache::Cache::new(), versions), gd))
}

fn check() -> Result<()> {
    let (index, gd) = open(&Config::load())?;
    println!("Сеть: {}", index.net.route);
    println!("Игра: {}", gd.display());
    println!("GD {}, Geode {}", index.versions().gd, index.versions().geode);
    let started = Instant::now();
    let page = index.search("", Sort::Downloads, 1)?;
    println!("Каталог: {} из {} модов за {:.1} с", page.data.len(), page.count, started.elapsed().as_secs_f32());
    let started = Instant::now();
    let v = index.latest("geode.node-ids")?;
    println!("Запрос версии: {} {} за {:.1} с", v.name, v.version, started.elapsed().as_secs_f32());
    Ok(())
}
