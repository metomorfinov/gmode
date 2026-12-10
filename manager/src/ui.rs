use crate::config::Config;
use crate::index::{Index, PER_PAGE, Page, Sort};
use crate::{game, install};
use eframe::egui::{self, Align, Button, Layout, load::Bytes};
use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};
use std::sync::mpsc::{Receiver, Sender, channel};
use std::sync::{Arc, Mutex};
use std::thread;

const LOGO_WORKERS: usize = 4;
const LOGO_SIZE: f32 = 44.0;
const SORTS: [(Sort, &str); 3] = [
    (Sort::Downloads, "Популярные"),
    (Sort::RecentlyUpdated, "Обновлённые"),
    (Sort::RecentlyPublished, "Новые"),
];

pub fn run() -> anyhow::Result<()> {
    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default().with_title("gmode").with_inner_size([860.0, 660.0]),
        ..Default::default()
    };
    eframe::run_native("gmode", options, Box::new(|cc| Ok(Box::new(App::new(cc)))))
        .map_err(|e| anyhow::anyhow!("{e}"))
}

enum Msg {
    Catalog(u64, Result<Page, String>),
    Installed(Result<Vec<Row>, String>),
    Logo(String, Option<Vec<u8>>),
    Progress(String),
    Finished(Result<String, String>),
}

struct Row {
    id: String,
    name: String,
    version: Option<String>,
    latest: Option<String>,
    outdated: bool,
}

enum Logo {
    Loading,
    Ready(Arc<[u8]>),
    Missing,
}

enum Action {
    Install(String),
    Remove(String),
}

#[derive(Clone, Copy, PartialEq)]
enum Tab {
    Catalog,
    Installed,
    Settings,
}

struct Ready {
    index: Arc<Index>,
    gd: PathBuf,
}

struct App {
    config: Config,
    ready: Option<Ready>,
    open_error: Option<String>,
    tx: Sender<Msg>,
    rx: Receiver<Msg>,
    logo_tx: Sender<(Arc<Index>, String)>,
    tab: Tab,
    query: String,
    sort: Sort,
    page: u32,
    catalog: Option<Page>,
    catalog_seq: u64,
    catalog_loading: bool,
    catalog_error: Option<String>,
    installed_ids: HashSet<String>,
    installed: Vec<Row>,
    installed_loading: bool,
    logos: HashMap<String, Logo>,
    busy: bool,
    status: String,
    proxy_edit: String,
    gd_edit: String,
}

impl App {
    fn new(cc: &eframe::CreationContext) -> Self {
        egui_extras::install_image_loaders(&cc.egui_ctx);
        let (tx, rx) = channel();
        let logo_tx = spawn_logo_workers(&cc.egui_ctx, &tx);
        let config = Config::load();
        let mut app = Self {
            proxy_edit: config.proxy.clone().unwrap_or_default(),
            gd_edit: config.gd_path.as_ref().map(|p| p.display().to_string()).unwrap_or_default(),
            config,
            ready: None,
            open_error: None,
            tx,
            rx,
            logo_tx,
            tab: Tab::Catalog,
            query: String::new(),
            sort: Sort::Downloads,
            page: 1,
            catalog: None,
            catalog_seq: 0,
            catalog_loading: false,
            catalog_error: None,
            installed_ids: HashSet::new(),
            installed: Vec::new(),
            installed_loading: false,
            logos: HashMap::new(),
            busy: false,
            status: String::new(),
        };
        app.reopen(&cc.egui_ctx);
        app
    }

    fn reopen(&mut self, ctx: &egui::Context) {
        match crate::open(&self.config) {
            Ok((index, gd)) => {
                self.ready = Some(Ready { index: Arc::new(index), gd });
                self.open_error = None;
                self.load_catalog(ctx);
                self.load_installed(ctx);
            }
            Err(e) => {
                self.ready = None;
                self.open_error = Some(format!("{e:#}"));
                self.tab = Tab::Settings;
            }
        }
    }

    fn spawn(&self, ctx: &egui::Context, job: impl FnOnce() -> Msg + Send + 'static) {
        let (tx, ctx) = (self.tx.clone(), ctx.clone());
        thread::spawn(move || {
            // The window may already be closed; nothing to report to then.
            let _ = tx.send(job());
            ctx.request_repaint();
        });
    }

    fn load_catalog(&mut self, ctx: &egui::Context) {
        let Some(ready) = &self.ready else { return };
        let index = ready.index.clone();
        let (query, sort, page) = (self.query.clone(), self.sort, self.page);
        self.catalog_seq += 1;
        let seq = self.catalog_seq;
        self.catalog_loading = true;
        self.spawn(ctx, move || Msg::Catalog(seq, index.search(&query, sort, page).map_err(|e| format!("{e:#}"))));
    }

    fn load_installed(&mut self, ctx: &egui::Context) {
        let Some(ready) = &self.ready else { return };
        let (index, gd) = (ready.index.clone(), ready.gd.clone());
        self.installed_ids = install::installed(&gd)
            .map(|list| list.into_iter().map(|m| m.id).collect())
            .unwrap_or_default();
        self.installed_loading = true;
        self.spawn(ctx, move || Msg::Installed(installed_rows(&index, &gd)));
    }

    fn run_action(&mut self, ctx: &egui::Context, action: Action) {
        let Some(ready) = &self.ready else { return };
        let (index, gd) = (ready.index.clone(), ready.gd.clone());
        self.busy = true;
        let (tx, repaint) = (self.tx.clone(), ctx.clone());
        match action {
            Action::Install(id) => {
                self.status = format!("Устанавливаю {id}…");
                self.spawn(ctx, move || {
                    let mut progress = |name: &str, done: u64, total: Option<u64>| {
                        let total = total.map_or(String::new(), |t| format!(" из {}", t / 1024));
                        let _ = tx.send(Msg::Progress(format!("{name}: {}{total} КБ", done / 1024)));
                        repaint.request_repaint();
                    };
                    let result = install::install(&index, &gd, &id, &mut progress);
                    Msg::Finished(result.map(|n| format!("Установлено: {}", n.join(", "))).map_err(|e| format!("{e:#}")))
                });
            }
            Action::Remove(id) => {
                self.status = format!("Удаляю {id}…");
                self.spawn(ctx, move || {
                    Msg::Finished(install::remove(&gd, &id).map(|()| format!("Удалён {id}")).map_err(|e| format!("{e:#}")))
                });
            }
        }
    }

    fn handle_messages(&mut self, ctx: &egui::Context) {
        while let Ok(msg) = self.rx.try_recv() {
            match msg {
                Msg::Catalog(seq, result) if seq == self.catalog_seq => {
                    self.catalog_loading = false;
                    match result {
                        Ok(page) => {
                            self.catalog = Some(page);
                            self.catalog_error = None;
                        }
                        Err(e) => self.catalog_error = Some(e),
                    }
                }
                Msg::Catalog(..) => {}
                Msg::Installed(result) => {
                    self.installed_loading = false;
                    match result {
                        Ok(rows) => self.installed = rows,
                        Err(e) => self.status = e,
                    }
                }
                Msg::Logo(id, bytes) => {
                    let logo = bytes.map_or(Logo::Missing, |b| Logo::Ready(b.into()));
                    self.logos.insert(id, logo);
                }
                Msg::Progress(text) => self.status = text,
                Msg::Finished(result) => {
                    self.busy = false;
                    self.status = result.unwrap_or_else(|e| format!("Ошибка: {e}"));
                    self.load_installed(ctx);
                }
            }
        }
    }

    fn top_bar(&mut self, ui: &mut egui::Ui) {
        ui.horizontal(|ui| {
            ui.selectable_value(&mut self.tab, Tab::Catalog, "Каталог");
            ui.selectable_value(&mut self.tab, Tab::Installed, "Установленные");
            ui.selectable_value(&mut self.tab, Tab::Settings, "Настройки");
            ui.with_layout(Layout::right_to_left(Align::Center), |ui| {
                if ui.button("▶ Запустить GD").clicked()
                    && let Err(e) = game::launch()
                {
                    self.status = format!("Не запустилась игра: {e:#}");
                }
            });
        });
    }

    fn catalog_tab(&mut self, ui: &mut egui::Ui) -> Option<Action> {
        let mut reload = false;
        ui.horizontal(|ui| {
            let search = ui.add(egui::TextEdit::singleline(&mut self.query).hint_text("Поиск модов").desired_width(260.0));
            reload |= search.lost_focus() && ui.input(|i| i.key_pressed(egui::Key::Enter));
            reload |= ui.button("Найти").clicked();
            let label = SORTS.iter().find(|(s, _)| *s == self.sort).map_or("", |(_, l)| *l);
            egui::ComboBox::from_id_salt("sort").selected_text(label).show_ui(ui, |ui| {
                for (sort, label) in SORTS {
                    reload |= ui.selectable_value(&mut self.sort, sort, label).changed();
                }
            });
            if self.catalog_loading {
                ui.spinner();
            }
        });
        if reload {
            self.page = 1;
        }
        if let Some(e) = &self.catalog_error {
            ui.colored_label(ui.visuals().error_fg_color, e);
        }
        let mut action = None;
        if let (Some(page), Some(ready)) = (&self.catalog, &self.ready) {
            let pages = page.count.div_ceil(PER_PAGE).max(1);
            ui.horizontal(|ui| {
                if ui.add_enabled(self.page > 1, Button::new("← Назад")).clicked() {
                    self.page -= 1;
                    reload = true;
                }
                ui.label(format!("{} / {pages} · всего {}", self.page, page.count));
                if ui.add_enabled(self.page < pages, Button::new("Вперёд →")).clicked() {
                    self.page += 1;
                    reload = true;
                }
            });
            ui.separator();
            egui::ScrollArea::vertical().auto_shrink(false).show(ui, |ui| {
                for m in &page.data {
                    let Some(v) = m.versions.first() else { continue };
                    let developers: Vec<&str> = m.developers.iter().map(|d| d.display_name.as_str()).collect();
                    ui.horizontal(|ui| {
                        logo_ui(ui, &mut self.logos, &self.logo_tx, &ready.index, &m.id);
                        ui.with_layout(Layout::right_to_left(Align::Center), |ui| {
                            if self.installed_ids.contains(&m.id) {
                                ui.add_enabled(false, Button::new("Установлен"));
                            } else if ui.add_enabled(!self.busy, Button::new("Установить")).clicked() {
                                action = Some(Action::Install(m.id.clone()));
                            }
                            ui.vertical(|ui| {
                                ui.horizontal(|ui| {
                                    ui.strong(&v.name);
                                    ui.weak(format!("v{}", v.version));
                                });
                                ui.weak(format!("{} · {} скачиваний", developers.join(", "), m.download_count));
                                if let Some(d) = &v.description {
                                    ui.label(d);
                                }
                            });
                        });
                    });
                    ui.separator();
                }
            });
        }
        if reload {
            self.load_catalog(ui.ctx());
        }
        action
    }

    fn installed_tab(&mut self, ui: &mut egui::Ui) -> Option<Action> {
        ui.horizontal(|ui| {
            if ui.add_enabled(!self.installed_loading, Button::new("Проверить обновления")).clicked() {
                self.load_installed(ui.ctx());
            }
            if self.installed_loading {
                ui.spinner();
            }
        });
        ui.separator();
        if self.installed.is_empty() && !self.installed_loading {
            ui.label("Модов пока нет. Поставь их во вкладке «Каталог».");
        }
        let Some(ready) = &self.ready else { return None };
        let mut action = None;
        egui::ScrollArea::vertical().auto_shrink(false).show(ui, |ui| {
            for row in &self.installed {
                ui.horizontal(|ui| {
                    logo_ui(ui, &mut self.logos, &self.logo_tx, &ready.index, &row.id);
                    ui.with_layout(Layout::right_to_left(Align::Center), |ui| {
                        if ui.add_enabled(!self.busy, Button::new("Удалить")).clicked() {
                            action = Some(Action::Remove(row.id.clone()));
                        }
                        if row.outdated && ui.add_enabled(!self.busy, Button::new("Обновить")).clicked() {
                            action = Some(Action::Install(row.id.clone()));
                        }
                        ui.vertical(|ui| {
                            ui.strong(&row.name);
                            let version = row.version.as_deref().unwrap_or("? (запусти игру)");
                            let latest = match (&row.latest, row.outdated) {
                                (Some(l), true) => format!(" → есть {l}"),
                                (Some(_), false) => " · актуальная".to_owned(),
                                (None, _) => " · нет в каталоге или нет сети".to_owned(),
                            };
                            ui.weak(format!("{} · v{version}{latest}", row.id));
                        });
                    });
                });
                ui.separator();
            }
        });
        action
    }

    fn settings_tab(&mut self, ui: &mut egui::Ui) {
        if let Some(e) = &self.open_error {
            ui.colored_label(ui.visuals().error_fg_color, e);
            ui.add_space(8.0);
        }
        ui.label("Прокси (пусто — взять из VPN/системы автоматически), например http://127.0.0.1:12334 или socks5://127.0.0.1:1080:");
        ui.text_edit_singleline(&mut self.proxy_edit);
        ui.add_space(8.0);
        ui.label("Папка Geometry Dash (пусто — найти через Steam):");
        ui.text_edit_singleline(&mut self.gd_edit);
        ui.add_space(8.0);
        if ui.button("Сохранить").clicked() {
            self.config.proxy = non_empty(&self.proxy_edit);
            self.config.gd_path = non_empty(&self.gd_edit).map(PathBuf::from);
            match self.config.save() {
                Ok(()) => {
                    self.status = "Настройки сохранены".to_owned();
                    self.reopen(ui.ctx());
                }
                Err(e) => self.status = format!("Не сохранить настройки: {e:#}"),
            }
        }
        if let Some(ready) = &self.ready {
            ui.add_space(8.0);
            ui.weak(format!("Сейчас: {} · {}", ready.index.net.route, ready.gd.display()));
        }
    }
}

impl eframe::App for App {
    fn ui(&mut self, ui: &mut egui::Ui, _frame: &mut eframe::Frame) {
        let ctx = ui.ctx().clone();
        self.handle_messages(&ctx);
        egui::Panel::top("top").show(ui, |ui| self.top_bar(ui));
        egui::Panel::bottom("status").show(ui, |ui| {
            if let Some(ready) = &self.ready {
                let v = ready.index.versions();
                ui.weak(format!("Сеть: {} · GD {} · Geode {}", ready.index.net.route, v.gd, v.geode));
            }
            ui.horizontal(|ui| {
                if self.busy {
                    ui.spinner();
                }
                ui.label(&self.status);
            });
        });
        let action = egui::CentralPanel::default()
            .show(ui, |ui| match self.tab {
                Tab::Catalog => self.catalog_tab(ui),
                Tab::Installed => self.installed_tab(ui),
                Tab::Settings => {
                    self.settings_tab(ui);
                    None
                }
            })
            .inner;
        if let Some(action) = action {
            self.run_action(&ctx, action);
        }
    }
}

fn logo_ui(
    ui: &mut egui::Ui,
    logos: &mut HashMap<String, Logo>,
    logo_tx: &Sender<(Arc<Index>, String)>,
    index: &Arc<Index>,
    id: &str,
) {
    let size = egui::vec2(LOGO_SIZE, LOGO_SIZE);
    match logos.get(id) {
        Some(Logo::Ready(bytes)) => {
            let image = egui::Image::from_bytes(format!("bytes://{id}.png"), Bytes::Shared(bytes.clone()));
            ui.add(image.fit_to_exact_size(size));
        }
        Some(Logo::Loading) => {
            ui.add_sized(size, egui::Spinner::new());
        }
        Some(Logo::Missing) => {
            ui.allocate_space(size);
        }
        None => {
            logos.insert(id.to_owned(), Logo::Loading);
            // Workers live as long as the app; a failed send only means it is shutting down.
            let _ = logo_tx.send((index.clone(), id.to_owned()));
            ui.add_sized(size, egui::Spinner::new());
        }
    }
}

fn spawn_logo_workers(ctx: &egui::Context, out: &Sender<Msg>) -> Sender<(Arc<Index>, String)> {
    let (tx, rx) = channel::<(Arc<Index>, String)>();
    let rx = Arc::new(Mutex::new(rx));
    for _ in 0..LOGO_WORKERS {
        let (rx, out, ctx) = (rx.clone(), out.clone(), ctx.clone());
        thread::spawn(move || {
            while let Some((index, id)) = rx.lock().ok().and_then(|r| r.recv().ok()) {
                let bytes = index.logo(&id).ok();
                if out.send(Msg::Logo(id, bytes)).is_err() {
                    break;
                }
                ctx.request_repaint();
            }
        });
    }
    tx
}

fn installed_rows(index: &Index, gd: &Path) -> Result<Vec<Row>, String> {
    let list = install::installed(gd).map_err(|e| format!("{e:#}"))?;
    Ok(thread::scope(|s| {
        let handles: Vec<_> = list
            .into_iter()
            .map(|m| {
                s.spawn(move || {
                    let latest = index.latest(&m.id).ok();
                    let outdated = latest.as_ref().is_some_and(|v| install::is_outdated(gd, v).unwrap_or(false));
                    Row {
                        name: latest.as_ref().map_or_else(|| m.id.clone(), |v| v.name.clone()),
                        latest: latest.map(|v| v.version),
                        id: m.id,
                        version: m.version,
                        outdated,
                    }
                })
            })
            .collect();
        handles.into_iter().filter_map(|h| h.join().ok()).collect()
    }))
}

fn non_empty(s: &str) -> Option<String> {
    Some(s.trim().to_owned()).filter(|s| !s.is_empty())
}
