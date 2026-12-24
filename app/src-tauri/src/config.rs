//! Shell settings from environment variables (no config file: the shell has almost nothing to set).

use std::io;
use std::net::{Ipv4Addr, SocketAddr, TcpListener};
use std::time::Duration;

/// simcore's default port (docs/interface.md); if it is taken, the shell picks a free one.
pub const DEFAULT_PORT: u16 = 47800;

/// Fixed port for simcore. The UI learns it when the window opens (`ui_init_script`).
pub const PORT_VARIABLE: &str = "TUNING_SIM_PORT";
/// Set to `1` to start simcore with `--no-audio` (e.g. on machines without a sound device).
pub const NO_AUDIO_VARIABLE: &str = "TUNING_SIM_NO_AUDIO";

/// How long simcore may take to accept connections. It loads two JSON files and opens the
/// audio device; that takes well under a second, so 10 s only trips when something is wrong.
const STARTUP_TIMEOUT: Duration = Duration::from_secs(10);

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ShellConfig {
    pub port: u16,
    /// True if the user chose the port; then a busy port is an error instead of a reason to move.
    pub port_is_fixed: bool,
    pub audio: bool,
    pub startup_timeout: Duration,
}

impl ShellConfig {
    pub fn from_env() -> Result<Self, String> {
        Self::from_lookup(|name| std::env::var(name).ok())
    }

    /// Builds the config from any variable source, so tests do not touch the process environment.
    pub fn from_lookup(lookup: impl Fn(&str) -> Option<String>) -> Result<Self, String> {
        let fixed_port = lookup(PORT_VARIABLE)
            .map(|text| parse_port(&text))
            .transpose()?;
        let audio = lookup(NO_AUDIO_VARIABLE).as_deref() != Some("1");
        Ok(Self {
            port: fixed_port.unwrap_or(DEFAULT_PORT),
            port_is_fixed: fixed_port.is_some(),
            audio,
            startup_timeout: STARTUP_TIMEOUT,
        })
    }

    /// simcore only listens on 127.0.0.1 (docs/interface.md), so that is where we wait for it.
    pub fn simcore_address(&self) -> SocketAddr {
        SocketAddr::from((Ipv4Addr::LOCALHOST, self.port))
    }

    /// Moves to a free port if the default one is taken, e.g. by a simcore from the terminal.
    /// `is_in_use` is a parameter so that tests need no real listener on the default port.
    pub fn avoid_busy_port(&mut self, is_in_use: impl Fn(SocketAddr) -> bool) -> io::Result<()> {
        if !self.port_is_fixed && is_in_use(self.simcore_address()) {
            self.port = free_port()?;
        }
        Ok(())
    }

    /// Runs in the page before the UI: tells it where simcore listens (ui/src/sim/createSource.ts).
    pub fn ui_init_script(&self) -> String {
        format!(
            "window.__TUNING_SIM_SIMCORE_URL__ = \"ws://{}\";",
            self.simcore_address()
        )
    }
}

/// Port 0 lets the operating system choose. Another program could take the port before simcore
/// binds it; then simcore's start fails with a clear message.
fn free_port() -> io::Result<u16> {
    let listener = TcpListener::bind((Ipv4Addr::LOCALHOST, 0))?;
    Ok(listener.local_addr()?.port())
}

fn parse_port(text: &str) -> Result<u16, String> {
    match text.trim().parse::<u16>() {
        Ok(port) if port != 0 => Ok(port),
        _ => Err(format!(
            "{PORT_VARIABLE} must be a port number 1..65535, got \"{text}\""
        )),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn config_from(pairs: &[(&str, &str)]) -> Result<ShellConfig, String> {
        ShellConfig::from_lookup(|name| {
            pairs
                .iter()
                .find(|(key, _)| *key == name)
                .map(|(_, value)| (*value).to_string())
        })
    }

    #[test]
    fn defaults_to_port_47800_with_audio() {
        let config = config_from(&[]).unwrap();
        assert_eq!(config.port, 47800);
        assert!(config.audio);
        assert_eq!(config.simcore_address().to_string(), "127.0.0.1:47800");
    }

    #[test]
    fn reads_port_and_no_audio() {
        let config = config_from(&[(PORT_VARIABLE, "47801"), (NO_AUDIO_VARIABLE, "1")]).unwrap();
        assert_eq!(config.port, 47801);
        assert!(!config.audio);
    }

    #[test]
    fn moves_away_from_a_busy_default_port() {
        let mut config = config_from(&[]).unwrap();
        config.avoid_busy_port(|_| true).unwrap();
        assert_ne!(config.port, DEFAULT_PORT);
        assert_ne!(config.port, 0);
    }

    #[test]
    fn keeps_a_free_or_a_chosen_port() {
        let mut free = config_from(&[]).unwrap();
        free.avoid_busy_port(|_| false).unwrap();
        assert_eq!(free.port, DEFAULT_PORT);

        let mut chosen = config_from(&[(PORT_VARIABLE, "47801")]).unwrap();
        chosen.avoid_busy_port(|_| true).unwrap();
        assert_eq!(chosen.port, 47801);
    }

    #[test]
    fn tells_the_ui_the_address() {
        let config = config_from(&[(PORT_VARIABLE, "47801")]).unwrap();
        assert_eq!(
            config.ui_init_script(),
            "window.__TUNING_SIM_SIMCORE_URL__ = \"ws://127.0.0.1:47801\";"
        );
    }

    #[test]
    fn rejects_invalid_ports() {
        for text in ["0", "65536", "-1", "abc", ""] {
            assert!(
                config_from(&[(PORT_VARIABLE, text)]).is_err(),
                "accepted {text:?}"
            );
        }
    }

    #[test]
    fn keeps_audio_unless_variable_is_exactly_one() {
        assert!(config_from(&[(NO_AUDIO_VARIABLE, "0")]).unwrap().audio);
    }
}
