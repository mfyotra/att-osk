#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT/build}"
# Keep the log private and off shared /tmp paths. The log can contain backend diagnostics.
umask 077
if [[ -z "${LOG:-}" ]]; then
  LOG_DIR="${XDG_RUNTIME_DIR:-${TMPDIR:-/tmp}}"
  LOG="$(mktemp -p "$LOG_DIR" att-osk-check.XXXXXX.log)"
fi
RETRY="${1:-}"

IS_WAYLAND=0
if [[ "${XDG_SESSION_TYPE:-}" == "wayland" || -n "${WAYLAND_DISPLAY:-}" ]]; then
  IS_WAYLAND=1
fi

if ! command -v rg >/dev/null 2>&1; then
  echo "[check] FAIL: ripgrep (rg) is required" >&2
  exit 1
fi

run_once() {
  local status=0
  : >"$LOG"

  echo "[check] build" | tee -a "$LOG"
  cmake -S "$ROOT" -B "$BUILD_DIR" >>"$LOG" 2>&1
  cmake --build "$BUILD_DIR" -j4 >>"$LOG" 2>&1

  echo "[check] tests" | tee -a "$LOG"
  QT_QPA_PLATFORM=offscreen ctest --test-dir "$BUILD_DIR" --output-on-failure >>"$LOG" 2>&1

  echo "[check] privacy/static guards" | tee -a "$LOG"
  # No obvious network/telemetry APIs in app/backend/ui code.
  if rg -n "QNetwork|QtNetwork|curl|http://|https://|telemetry|analytics|sentry" "$ROOT/src" "$ROOT/CMakeLists.txt" >>"$LOG" 2>&1; then
    echo "[check] FAIL: network/telemetry pattern found" | tee -a "$LOG"
    return 1
  fi
  # No clipboard access (matches the APIs, not the portal's clipboard_enabled result field).
  if rg -n "QClipboard|QGuiApplication::clipboard|QApplication::clipboard" "$ROOT/src" >>"$LOG" 2>&1; then
    echo "[check] FAIL: clipboard access pattern found" | tee -a "$LOG"
    return 1
  fi
  # No privileged input devices or escalation helpers.
  if rg -n "/dev/uinput|\bsudo\b|\bpkexec\b|\bsetuid\b" "$ROOT/src" >>"$LOG" 2>&1; then
    echo "[check] FAIL: privileged device/escalation pattern found" | tee -a "$LOG"
    return 1
  fi
  # No autostart/service integration.
  if rg -n "autostart|systemd|\.service\b|\.desktop\b" "$ROOT/src" >>"$LOG" 2>&1; then
    echo "[check] FAIL: autostart/service pattern found" | tee -a "$LOG"
    return 1
  fi
  # No legacy project-name residue.
  if rg -n --glob '!tools/check-requirements.sh' "osk-linux|osk_linux" "$ROOT/src" "$ROOT/README.md" "$ROOT/CMakeLists.txt" "$ROOT/tools" "$ROOT/tests" "$ROOT/docs" >>"$LOG" 2>&1; then
    echo "[check] FAIL: legacy project-name residue found" | tee -a "$LOG"
    return 1
  fi

  echo "[check] runtime self-check" | tee -a "$LOG"
  # Default self-check is non-injecting: it must not type into the focused window.
  # Set CHECK_INJECT=1 to exercise the real injection path (this deliberately types a key).
  self_check_args=(--self-check)
  if [[ "${CHECK_INJECT:-0}" == "1" ]]; then
    self_check_args+=(--self-check-inject)
  fi
  if [[ "$IS_WAYLAND" == "1" ]]; then
    QT_QPA_PLATFORM=wayland OSK_DEBUG_BACKEND=1 timeout 15 "$BUILD_DIR/att-osk" "${self_check_args[@]}" >>"$LOG" 2>&1 || status=$?
  else
    QT_QPA_PLATFORM=offscreen OSK_DEBUG_BACKEND=1 timeout 15 "$BUILD_DIR/att-osk" "${self_check_args[@]}" >>"$LOG" 2>&1 || status=$?
  fi

  if [[ $status -ne 0 ]]; then
    echo "[check] FAIL: self-check exited $status (see $LOG)" | tee -a "$LOG"
    return 1
  fi

  if ! rg -q "selfcheck result=pass" "$LOG"; then
    echo "[check] FAIL: missing selfcheck pass marker (see $LOG)" | tee -a "$LOG"
    return 1
  fi

  # Required markers for no-focus-steal check.
  if ! rg -q "selfcheck after activeWindow=0" "$LOG"; then
    echo "[check] FAIL: focus/activation requirement not met (see $LOG)" | tee -a "$LOG"
    return 1
  fi
  if ! rg -q "selfcheck result=pass" "$LOG"; then
    echo "[check] FAIL: selfcheck did not pass (see $LOG)" | tee -a "$LOG"
    return 1
  fi
  # Injection evidence is required only when injection was explicitly requested.
  if [[ "${CHECK_INJECT:-0}" == "1" ]]; then
    if ! rg -q "keyevent .*reply=ok|NotifyKeyboardKeysym .*reply=ok" "$LOG"; then
      echo "[check] FAIL: no successful injection evidence (see $LOG)" | tee -a "$LOG"
      return 1
    fi
  fi
  # Movability: dragging must move the overlay DURING the drag (never release/click-only),
  # and the move must actually be committed/presented, not just update internal state.
  if ! rg -q "selfcheck drag live=1" "$LOG"; then
    echo "[check] FAIL: drag/move requirement not met (see $LOG)" | tee -a "$LOG"
    return 1
  fi
  # The drag must place the surface exactly where the pointer/grab offset implies, and a repeated
  # identical move event must be a no-op (no jitter / no extra commit).
  if ! rg -q "selfcheck drag live=1 .*exact=1 noop=1" "$LOG"; then
    echo "[check] FAIL: drag must follow the pointer exactly without jitter (see $LOG)" | tee -a "$LOG"
    return 1
  fi
  # On Wayland a margin change only moves a layer-shell surface when the surface is committed.
  if [[ "$IS_WAYLAND" == "1" ]]; then
    # Secure default: on Wayland, auto must use the portal, never the X11 fallback.
    # (X11 is only allowed as an explicit opt-in via OSK_BACKEND=x11, which this gate does not set.)
    if ! rg -q "backend active=portal" "$LOG"; then
      echo "[check] FAIL: Wayland default did not use the portal (see $LOG)" | tee -a "$LOG"
      return 1
    fi
    if rg -q "backend active=x11" "$LOG"; then
      echo "[check] FAIL: Wayland default selected the X11 fallback (see $LOG)" | tee -a "$LOG"
      return 1
    fi
    # Require evidence that a repaint (and therefore a commit) happened during the drag.
    if ! rg -q "selfcheck drag live=1 .*repainted=1" "$LOG"; then
      echo "[check] FAIL: Wayland drag not committed/repainted during drag (see $LOG)" | tee -a "$LOG"
      return 1
    fi
    # The Wayland drag is computed from pointer-inside-window coordinates, because global pointer
    # positions become stale once the layer surface moves.
    if ! rg -q "selfcheck drag live=1 source=local" "$LOG"; then
      echo "[check] FAIL: Wayland drag not using pointer-local coordinates (see $LOG)" | tee -a "$LOG"
      return 1
    fi
    # Regression guard: the move must be applied+presented during the drag.
    if ! rg -q "selfcheck drag live=1 .*presented=1" "$LOG"; then
      echo "[check] FAIL: drag apply/present marker missing (see $LOG)" | tee -a "$LOG"
      return 1
    fi
    # Extreme drags must clamp to a safe edge instead of going off-screen.
    if ! rg -q "selfcheck drag clamp edge=1" "$LOG"; then
      echo "[check] FAIL: drag clamp requirement not met (see $LOG)" | tee -a "$LOG"
      return 1
    fi
  else
    if ! rg -q "selfcheck drag live=1 source=global" "$LOG"; then
      echo "[check] FAIL: live drag source marker missing (see $LOG)" | tee -a "$LOG"
      return 1
    fi
  fi
  # Visibility: window/overlay must remain on-screen (catches off-screen margins/regressions).
  if ! rg -q "selfcheck visible=1 onScreen=1" "$LOG"; then
    echo "[check] FAIL: visibility/on-screen requirement not met (see $LOG)" | tee -a "$LOG"
    return 1
  fi
  if rg -q "selfcheck .*onScreen=0|window-offscreen" "$LOG"; then
    echo "[check] FAIL: window went off-screen (see $LOG)" | tee -a "$LOG"
    return 1
  fi

  echo "[check] PASS (log: $LOG)" | tee -a "$LOG"
  return 0
}

if [[ "$RETRY" == "--retry" ]]; then
  attempts="${CHECK_RETRY_ATTEMPTS:-3}"
  n=1
  while [[ $n -le $attempts ]]; do
    echo "[check] attempt $n/$attempts" | tee -a "$LOG"
    if run_once; then
      exit 0
    fi
    n=$((n+1))
  done
  echo "[check] FAIL: exhausted retries (see $LOG)" | tee -a "$LOG"
  exit 1
else
  run_once
fi
