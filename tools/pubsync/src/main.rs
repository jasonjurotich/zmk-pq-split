// zmk-pubsync: publish the PRIVATE repo jasonjurotich/zmk-ble-midi to the
// PUBLIC repo jasonjurotich/zmk-pq-split (owner 2026-12-04: "make a copy
// public so others can use it, especially for the security; it updates
// itself when we update the private one").
//
// Runs on this Mac every 5 min (tools/launchd/...zmk-pubsync.plist), because
// GitHub Actions is off on every repo but domuviv2 (owner rule 2026-11-05,
// hook guard_no_github_actions). For each branch (main, dongle) whose pushed
// head changed since the last sync:
//   1. snapshot = `git archive origin/<branch>`: tracked files only, so a
//      gitignored secret (corne5-config/private-macros.dtsi, .env) can never
//      leave; .github/ dropped;
//   2. gitleaks scans the snapshot, then every value of the private .env is
//      searched for verbatim; any hit = nothing is published, logged by key
//      name (never the value);
//   3. the public branch gets the snapshot as ONE commit, author = GitHub
//      no-reply address, fixed message (no private history, no email, no
//      unscanned commit text).

use anyhow::{Context, Result, bail};
use std::fs;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

const BRANCHES: [&str; 2] = ["main", "dongle"];
const PUBLIC_URL: &str = "https://github.com/jasonjurotich/zmk-pq-split.git";
const AUTHOR: &str = "jasonjurotich";
const AUTHOR_EMAIL: &str = "17115778+jasonjurotich@users.noreply.github.com";
/// The public GitHub handle: it is in the .env as several usernames, and in
/// the repo (URLs, LICENSE). Not a secret.
const PUBLIC_HANDLE: &str = "jasonjurotich";
/// Shorter .env values match by chance (words, numbers): not secrets.
const MIN_SECRET_LEN: usize = 12;

fn home() -> PathBuf {
  PathBuf::from(std::env::var("HOME").unwrap_or_default())
}

fn private_repo() -> PathBuf {
  home().join("Documents/RUSTDEV/zmk-ble-midi")
}

fn private_env() -> PathBuf {
  home().join("Documents/RUSTDEV/full_rust_terminal_config_private/.env")
}

fn state_dir() -> PathBuf {
  home().join("Documents/zmk-workspace/pubsync")
}

fn main() {
  if let Err(e) = run() {
    log(&format!("FAILED: {e:#}"));
    std::process::exit(1);
  }
}

fn run() -> Result<()> {
  fs::create_dir_all(state_dir())?;
  git(&private_repo(), &["fetch", "-q", "origin"])
    .context("fetch the private repo")?;
  let public = ensure_public_clone()?;
  for branch in BRANCHES {
    sync_branch(&public, branch).with_context(|| format!("branch {branch}"))?;
  }
  Ok(())
}

fn sync_branch(public: &Path, branch: &str) -> Result<()> {
  let sha =
    git_out(&private_repo(), &["rev-parse", &format!("origin/{branch}")])?;
  let marker = state_dir().join(format!("{branch}.synced"));
  if fs::read_to_string(&marker).is_ok_and(|s| s.trim() == sha) {
    return Ok(());
  }
  let snap = state_dir().join(format!("snap-{branch}"));
  if snap.exists() {
    fs::remove_dir_all(&snap)?;
  }
  fs::create_dir_all(&snap)?;
  archive(&sha, &snap)?;
  let github = snap.join(".github");
  if github.exists() {
    fs::remove_dir_all(github)?;
  }
  scan(&snap)?;
  publish(public, branch, &sha, &snap)?;
  fs::write(&marker, &sha)?;
  fs::remove_dir_all(&snap)?;
  Ok(())
}

/// `git archive <sha> | tar -x -C <dir>`: tracked files at that commit only.
fn archive(sha: &str, dir: &Path) -> Result<()> {
  let mut git = Command::new("git")
    .args(["-C"])
    .arg(private_repo())
    .args(["archive", sha])
    .stdout(Stdio::piped())
    .spawn()?;
  let out = git.stdout.take().context("git archive stdout")?;
  let tar = Command::new("tar")
    .args(["-x", "-C"])
    .arg(dir)
    .stdin(out)
    .status()?;
  if !git.wait()?.success() || !tar.success() {
    bail!("git archive {sha} failed");
  }
  Ok(())
}

/// gitleaks, then every private .env value verbatim. Any hit stops the sync.
fn scan(dir: &Path) -> Result<()> {
  let leaks = Command::new("/opt/homebrew/bin/gitleaks")
    .args(["dir", "--redact", "--no-banner", "--log-level", "error"])
    .arg(dir)
    .status()
    .context("run gitleaks (brew install gitleaks)")?;
  if !leaks.success() {
    bail!("gitleaks found a possible secret: NOT published");
  }
  let env = fs::read_to_string(private_env()).context("read private .env")?;
  let files = all_files(dir)?;
  let contents: Vec<Vec<u8>> =
    files.iter().filter_map(|f| fs::read(f).ok()).collect();
  for line in env.lines() {
    let line = line.trim();
    if line.is_empty() || line.starts_with('#') {
      continue;
    }
    let Some((key, value)) = line.split_once('=') else {
      continue;
    };
    let value = value.trim().trim_matches('"').trim_matches('\'');
    if value.len() < MIN_SECRET_LEN || value == PUBLIC_HANDLE {
      continue;
    }
    if contents.iter().any(|c| contains(c, value.as_bytes())) {
      bail!(
        "value of private .env key {key} is in the snapshot: NOT published"
      );
    }
  }
  Ok(())
}

fn contains(hay: &[u8], needle: &[u8]) -> bool {
  hay.windows(needle.len()).any(|w| w == needle)
}

fn all_files(dir: &Path) -> Result<Vec<PathBuf>> {
  let mut out = Vec::new();
  let mut stack = vec![dir.to_path_buf()];
  while let Some(d) = stack.pop() {
    for entry in fs::read_dir(&d)? {
      let path = entry?.path();
      if path.is_dir() {
        stack.push(path);
      } else {
        out.push(path);
      }
    }
  }
  Ok(out)
}

/// The persistent clone of the public repo (created on the first run).
fn ensure_public_clone() -> Result<PathBuf> {
  let public = state_dir().join("public");
  if !public.join(".git").exists() {
    git(&state_dir(), &["clone", "-q", PUBLIC_URL, "public"])?;
  }
  git(&public, &["fetch", "-q", "--prune", "origin"])?;
  Ok(public)
}

fn publish(public: &Path, branch: &str, sha: &str, snap: &Path) -> Result<()> {
  let remote = format!("origin/{branch}");
  let exists = git(public, &["rev-parse", "-q", "--verify", &remote]).is_ok();
  if exists {
    git(public, &["checkout", "-q", "-B", branch, &remote])?;
  } else {
    git(public, &["checkout", "-q", "--orphan", branch])?;
  }
  // Replace the whole tree with the snapshot (deletions included).
  let _ = git(public, &["rm", "-rq", "--cached", "--ignore-unmatch", "."]);
  let status = Command::new("rsync")
    .args(["-a", "--delete", "--exclude", ".git"])
    .arg(format!("{}/", snap.display()))
    .arg(format!("{}/", public.display()))
    .status()?;
  if !status.success() {
    bail!("rsync snapshot failed");
  }
  git(public, &["add", "-A"])?;
  if git(public, &["diff", "--cached", "--quiet"]).is_ok() && exists {
    log(&format!("{branch}: {} unchanged", &sha[..7]));
    return Ok(());
  }
  let message = format!("Sync from private {}", &sha[..7]);
  git(
    public,
    &[
      "-c",
      &format!("user.name={AUTHOR}"),
      "-c",
      &format!("user.email={AUTHOR_EMAIL}"),
      "commit",
      "-q",
      "-m",
      &message,
    ],
  )?;
  git(public, &["push", "-q", "origin", &format!("HEAD:{branch}")])?;
  log(&format!("{branch}: published {}", &sha[..7]));
  Ok(())
}

fn git(dir: &Path, args: &[&str]) -> Result<()> {
  let out = Command::new("git").arg("-C").arg(dir).args(args).output()?;
  if !out.status.success() {
    bail!(
      "git {} failed: {}",
      args.join(" "),
      String::from_utf8_lossy(&out.stderr).trim()
    );
  }
  Ok(())
}

fn git_out(dir: &Path, args: &[&str]) -> Result<String> {
  let out = Command::new("git").arg("-C").arg(dir).args(args).output()?;
  if !out.status.success() {
    bail!("git {} failed", args.join(" "));
  }
  Ok(String::from_utf8_lossy(&out.stdout).trim().to_string())
}

fn log(msg: &str) {
  let line = format!("{} {msg}\n", now());
  eprint!("{line}");
  let path = home().join("Documents/zmk-workspace/pubsync.log");
  if let Ok(mut f) = fs::OpenOptions::new().create(true).append(true).open(path)
  {
    use std::io::Write;
    let _ = f.write_all(line.as_bytes());
  }
}

fn now() -> String {
  Command::new("date")
    .arg("+%F %T")
    .output()
    .map(|o| String::from_utf8_lossy(&o.stdout).trim().to_string())
    .unwrap_or_default()
}
