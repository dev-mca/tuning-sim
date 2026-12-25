// Hide the console window that Windows would otherwise open next to the app in release builds.
#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

//! Desktop shell: starts simcore, shows the UI once simcore accepts connections, stops simcore
//! on exit (ADR 0009). The UI talks to simcore directly over WebSocket, not through Tauri.

use std::sync::{Mutex, PoisonError, mpsc};
use std::thread;
use std::time::{Duration, Instant};

use tauri::path::BaseDirectory;
use tauri::{AppHandle, Manager, RunEvent};
use tauri_plugin_dialog::{DialogExt, MessageDialogKind};
use tuning_sim_shell::config::{PORT_VARIABLE, ShellConfig};
use tuning_sim_shell::probe;
use tuning_sim_shell::restart::RestartLimiter;
use tuning_sim_shell::sidecar::{self, ShutdownOutcome, Sidecar, StartupError};

const MAIN_WINDOW: &str = "main";
/// Name in bundle.externalBin (tauri.conf.json), without the target-triple suffix.
const SIMCORE_BINARY: &str = "tuning-sim-simcore";
/// Folder with engines/ and tables/, copied by bundle.resources.
const SHARED_RESOURCE_DIR: &str = "shared";
/// simcore normally stops within milliseconds after SIGTERM (it joins three threads).
const SHUTDOWN_GRACE: Duration = Duration::from_secs(3);
/// How often the running simcore is checked, and how many crashes we repair silently.
const WATCH_INTERVAL: Duration = Duration::from_millis(500);
const MAX_RESTARTS: usize = 3;
const RESTART_WINDOW: Duration = Duration::from_secs(60);
/// Exit code when simcore cannot be started; 2 is used for invalid settings.
const EXIT_STARTUP_FAILED: i32 = 1;
const EXIT_INVALID_CONFIG: i32 = 2;

/// The running simcore, shared between the start-up thread and the exit handler.
#[derive(Default)]
struct SimcoreState(Mutex<Option<Sidecar>>);

fn main() {
    let mut config = ShellConfig::from_env().unwrap_or_else(|error| {
        eprintln!("tuning-sim: {error}");
        std::process::exit(EXIT_INVALID_CONFIG);
    });
    if let Err(error) = config.avoid_busy_port(probe::is_port_in_use) {
        eprintln!("tuning-sim: cannot find a free port: {error}");
        std::process::exit(EXIT_STARTUP_FAILED);
    }
    let address_plugin = tauri::plugin::Builder::<tauri::Wry>::new("simcore-address")
        .js_init_script(config.ui_init_script())
        .build();

    let app = tauri::Builder::default()
        .plugin(tauri_plugin_dialog::init())
        .plugin(address_plugin)
        .manage(SimcoreState::default())
        .setup(move |app| {
            // Runs on the main thread. That matters: simcore's parent-death signal is tied to
            // the thread that starts it (sidecar.rs, stop_with_parent).
            let launched = launch_simcore(app.handle(), &config);
            let handle = app.handle().clone();
            thread::spawn(move || match launched {
                Ok(()) => {
                    if wait_and_show_ui(&handle, &config) {
                        keep_simcore_running(&handle, &config);
                    }
                }
                Err(message) => quit_with_error(&handle, &message),
            });
            Ok(())
        })
        .build(tauri::generate_context!())
        .expect("cannot build the Tauri application");

    app.run(|handle, event| {
        if let RunEvent::Exit = event {
            stop_simcore(handle);
        }
    });
}

fn launch_simcore(app: &AppHandle, config: &ShellConfig) -> Result<(), String> {
    let address = config.simcore_address();
    // Without this check we would "find" a simcore that is already running (e.g. the user's
    // own from the terminal) and our sidecar would quietly fail to bind.
    if probe::is_port_in_use(address) {
        return Err(format!(
            "Port {} is already in use, probably by another simcore.\n\
             Stop it, choose another {PORT_VARIABLE}, or leave it unset to use any free port.",
            config.port
        ));
    }
    let binary = sidecar::sidecar_path(SIMCORE_BINARY).map_err(|error| error.to_string())?;
    let shared_dir = app
        .path()
        .resolve(SHARED_RESOURCE_DIR, BaseDirectory::Resource)
        .map_err(|error| format!("cannot locate the bundled engine data: {error}"))?;
    let args = sidecar::simcore_args(&shared_dir, config.port, config.audio);
    let simcore = Sidecar::spawn(&binary, &args).map_err(|error| error.to_string())?;
    eprintln!(
        "tuning-sim: started simcore (pid {}) on {address}",
        simcore.pid()
    );
    *lock_state(app) = Some(simcore);
    Ok(())
}

fn wait_for_simcore(app: &AppHandle, config: &ShellConfig) -> Result<(), StartupError> {
    sidecar::wait_until_ready(config.simcore_address(), config.startup_timeout, || {
        lock_state(app).as_mut().and_then(Sidecar::exit_error)
    })
}

/// Returns false if the app is about to quit because simcore or the window failed.
fn wait_and_show_ui(app: &AppHandle, config: &ShellConfig) -> bool {
    let address = config.simcore_address();
    if let Err(error) = wait_for_simcore(app, config) {
        quit_with_error(app, &error.to_string());
        return false;
    }
    eprintln!("tuning-sim: simcore accepts connections on {address}");
    let Some(window) = app.get_webview_window(MAIN_WINDOW) else {
        quit_with_error(app, "main window missing in tauri.conf.json");
        return false;
    };
    if let Err(error) = window.show().and_then(|()| window.set_focus()) {
        quit_with_error(app, &format!("cannot show the main window: {error}"));
        return false;
    }
    true
}

/// Restarts simcore on the same port when it crashes; the UI reconnects by itself. Returns when
/// the app quits (stop_simcore takes the sidecar) or when simcore keeps crashing.
fn keep_simcore_running(app: &AppHandle, config: &ShellConfig) {
    let mut limiter = RestartLimiter::new(MAX_RESTARTS, RESTART_WINDOW);
    loop {
        thread::sleep(WATCH_INTERVAL);
        let crash = match lock_state(app).as_mut() {
            Some(simcore) => simcore.exit_error(),
            None => return, // the app is quitting
        };
        let Some(crash) = crash else { continue };
        eprintln!("tuning-sim: simcore is gone: {crash}");
        if !limiter.allow(Instant::now()) {
            quit_with_error(app, &format!("simcore keeps crashing.\n{crash}"));
            return;
        }
        let restarted = relaunch_on_main_thread(app, config)
            .and_then(|()| wait_for_simcore(app, config).map_err(|error| error.to_string()));
        if let Err(message) = restarted {
            quit_with_error(app, &message);
            return;
        }
        eprintln!("tuning-sim: simcore restarted");
    }
}

/// simcore's parent-death signal is tied to the thread that starts it, so it must be started
/// from the main thread, which lives as long as the app (sidecar.rs, stop_with_parent).
fn relaunch_on_main_thread(app: &AppHandle, config: &ShellConfig) -> Result<(), String> {
    let (sender, receiver) = mpsc::channel();
    let handle = app.clone();
    let config = config.clone();
    app.run_on_main_thread(move || {
        let _ = sender.send(launch_simcore(&handle, &config)); // the receiver waits below
    })
    .map_err(|error| error.to_string())?;
    receiver.recv().map_err(|error| error.to_string())?
}

/// Shows the reason in a dialog (a desktop app has no visible terminal) and quits. Quitting
/// goes through RunEvent::Exit, so a half-started simcore is stopped as well.
fn quit_with_error(app: &AppHandle, message: &str) {
    eprintln!("tuning-sim: {message}");
    app.dialog()
        .message(message)
        .title("tuning-sim cannot run simcore")
        .kind(MessageDialogKind::Error)
        .blocking_show(); // fine here: we are never on the main thread
    app.exit(EXIT_STARTUP_FAILED);
}

fn stop_simcore(app: &AppHandle) {
    let Some(mut simcore) = lock_state(app).take() else {
        return;
    };
    let pid = simcore.pid();
    match simcore.shutdown(SHUTDOWN_GRACE) {
        Ok(ShutdownOutcome::Stopped(status)) => {
            eprintln!("tuning-sim: simcore (pid {pid}) stopped ({status})");
        }
        Ok(ShutdownOutcome::Killed(status)) => {
            eprintln!("tuning-sim: simcore (pid {pid}) ignored SIGTERM, killed ({status})");
        }
        Ok(ShutdownOutcome::AlreadyExited(status)) => {
            eprintln!("tuning-sim: simcore (pid {pid}) had already exited ({status})");
        }
        Err(error) => eprintln!("tuning-sim: cannot stop simcore (pid {pid}): {error}"),
    }
}

fn lock_state(app: &AppHandle) -> std::sync::MutexGuard<'_, Option<Sidecar>> {
    // A panic while holding the lock leaves the Option intact, so recovering is safe.
    app.state::<SimcoreState>()
        .inner()
        .0
        .lock()
        .unwrap_or_else(PoisonError::into_inner)
}
