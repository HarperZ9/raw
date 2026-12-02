"""Real-time non-console DirectInput gameplay driver for RAW live Skyrim playtesting.

Drives SkyrimSE.exe purely via hardware scan codes and 60 Hz relative mouse motion
(walking, sprinting, strafing, jumping, 1st/3rd-person POV + camera zoom, weapon
draw/sheathe, light/power attacks, blocking, shout, and world E-interaction) while
sampling proxy frame-rate telemetry and full-resolution viewport PNG captures.
Original work, MIT.
"""
from __future__ import annotations

import ctypes
import time
from pathlib import Path
from typing import Sequence

import game as G

SPECIAL_SCANS = {
    "esc": 0x01, "tab": 0x0F, "enter": 0x1C, "lctrl": 0x1D, "lshift": 0x2A,
    "lalt": 0x38, "space": 0x39, "capslock": 0x3A,
    "f1": 0x3B, "f2": 0x3C, "f3": 0x3D, "f4": 0x3E, "f5": 0x3F,
    "f6": 0x40, "f7": 0x41, "f8": 0x42, "f9": 0x43, "f10": 0x44, "f11": 0x57, "f12": 0x58,
}
MOUSE_DOWN = {"left": 0x0002, "right": 0x0008, "middle": 0x0020}
MOUSE_UP = {"left": 0x0004, "right": 0x0010, "middle": 0x0040}


def resolve_scan(name: str) -> int:
    k = name.lower()
    if k in SPECIAL_SCANS:
        return SPECIAL_SCANS[k]
    if k in G.SCAN:
        return G.SCAN[k]
    raise ValueError(f"Unknown gameplay key: {name!r}")


def tap_key(name: str, hold_s: float = 0.07, post_s: float = 0.08) -> None:
    if not G.focus(6):
        raise RuntimeError("Skyrim window could not be focused for tap_key")
    sc = resolve_scan(name)
    G.key(sc, False)
    time.sleep(hold_s)
    G.key(sc, True)
    time.sleep(post_s)


def mouse_btn(button: str, is_up: bool) -> None:
    flags = MOUSE_UP[button] if is_up else MOUSE_DOWN[button]
    inp = G.INPUT(type=0)
    inp.mi = G.MI(0, 0, 0, flags, 0, None)
    G.u32.SendInput(1, ctypes.byref(inp), ctypes.sizeof(G.INPUT))


def mouse_wheel(notches: int, step_delay: float = 0.05) -> None:
    if not G.focus(6):
        raise RuntimeError("Skyrim window could not be focused for mouse_wheel")
    step = 120 if notches > 0 else -120
    for _ in range(abs(notches)):
        inp = G.INPUT(type=0)
        inp.mi = G.MI(0, 0, step & 0xFFFFFFFF, 0x0800, 0, None)
        G.u32.SendInput(1, ctypes.byref(inp), ctypes.sizeof(G.INPUT))
        time.sleep(step_delay)


def smooth_look(dx_total: int, dy_total: int, duration_s: float = 0.6, hz: int = 60) -> None:
    if not G.focus(6):
        raise RuntimeError("Skyrim window could not be focused for smooth_look")
    ticks = max(1, int(round(duration_s * hz)))
    dt = duration_s / ticks
    acc_x, acc_y = 0.0, 0.0
    sent_x, sent_y = 0, 0
    for _ in range(ticks):
        acc_x += dx_total / ticks
        acc_y += dy_total / ticks
        step_x = int(round(acc_x)) - sent_x
        step_y = int(round(acc_y)) - sent_y
        sent_x += step_x
        sent_y += step_y
        if step_x or step_y:
            inp = G.INPUT(type=0)
            inp.mi = G.MI(step_x, step_y, 0, 0x0001, 0, None)
            G.u32.SendInput(1, ctypes.byref(inp), ctypes.sizeof(G.INPUT))
        time.sleep(dt)


def move_and_look(
    keys: Sequence[str], duration_s: float, dx_total: int = 0, dy_total: int = 0,
    sprint: bool = False, jump_at_frac: float = -1.0, hz: int = 60,
) -> None:
    if not G.focus(6):
        raise RuntimeError("Skyrim window could not be focused for move_and_look")
    held = [resolve_scan(k) for k in keys]
    if sprint:
        held.append(SPECIAL_SCANS["lalt"])
    ticks = max(1, int(round(duration_s * hz)))
    dt = duration_s / ticks
    jump_tick = int(round(jump_at_frac * ticks)) if 0.0 <= jump_at_frac <= 1.0 else -1
    acc_x, acc_y, sent_x, sent_y = 0.0, 0.0, 0, 0
    try:
        for sc in held:
            G.key(sc, False)
        for t in range(ticks):
            if t == jump_tick:
                G.key(SPECIAL_SCANS["space"], False)
            elif t == jump_tick + 4:
                G.key(SPECIAL_SCANS["space"], True)
            acc_x += dx_total / ticks
            acc_y += dy_total / ticks
            sx, sy = int(round(acc_x)) - sent_x, int(round(acc_y)) - sent_y
            sent_x += sx
            sent_y += sy
            if sx or sy:
                inp = G.INPUT(type=0)
                inp.mi = G.MI(sx, sy, 0, 0x0001, 0, None)
                G.u32.SendInput(1, ctypes.byref(inp), ctypes.sizeof(G.INPUT))
            time.sleep(dt)
    finally:
        G.key(SPECIAL_SCANS["space"], True)
        for sc in reversed(held):
            G.key(sc, True)


def attack_or_block(hand: str = "right", hold_s: float = 0.12, post_s: float = 0.25) -> None:
    if not G.focus(6):
        raise RuntimeError("Skyrim window could not be focused for attack_or_block")
    btns = ("left", "right") if hand == "dual" else (("left",) if hand == "right" else ("right",))
    try:
        for b in btns:
            mouse_btn(b, False)
        time.sleep(hold_s)
    finally:
        for b in btns:
            mouse_btn(b, True)
    time.sleep(post_s)


def capture_viewport_png(game_dir: Path, out_png: Path, sample_fps_s: float = 1.0) -> dict:
    from PIL import ImageGrab
    G.focus(8)
    s0 = G.status(game_dir)
    t0 = time.perf_counter()
    time.sleep(sample_fps_s)
    s1 = G.status(game_dir)
    dt = max(1e-3, time.perf_counter() - t0)
    dp = max(0, s1.get("presents", 0) - s0.get("presents", 0))
    fps = round(dp / dt, 1)
    frame_ms = round(1000.0 / fps, 2) if fps > 0 else 0.0
    G.focus(8)
    time.sleep(0.08)
    h = G.window()
    bbox = None
    if h:
        rect = G.wintypes.RECT()
        G.u32.GetClientRect(h, ctypes.byref(rect))
        pt0 = G.wintypes.POINT(0, 0)
        G.u32.ClientToScreen(h, ctypes.byref(pt0))
        if rect.right > 0 and rect.bottom > 0:
            bbox = (pt0.x, pt0.y, pt0.x + rect.right, pt0.y + rect.bottom)
    im = ImageGrab.grab(bbox=bbox)
    out_png.parent.mkdir(parents=True, exist_ok=True)
    im.save(out_png, format="PNG")
    return {"png": out_png.name, "size": im.size, "bytes": out_png.stat().st_size, "measured_fps": fps, "frame_ms": frame_ms, "world_frames": s1.get("world", 0)}
