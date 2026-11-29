#!/usr/bin/env python3
"""Doom 64 Splitscreen patcher: window front-end for patch.py (Python standard library / tkinter only).

  python patcher_gui.py

Test hooks (never show a window; for CI and developers):
  python patcher_gui.py --describe                      print the widget layout and tooltip text
  python patcher_gui.py --selftest ROM OUT [--no-limewar] [--bd64 DIR]
                                                        drive the real window logic (withdrawn) end to end
"""
import os
import queue
import sys
import threading
import traceback

import patch

try:
    import tkinter as tk
    from tkinter import ttk, filedialog, messagebox
except ImportError:  # some Linux Pythons ship without Tk
    tk = None

TITLE = "Doom 64 Splitscreen Patcher"
BD64_URL = "https://www.moddb.com/mods/brutal-doom-64"
BD64_HINT = ("Optional. Converts the 9 deathmatch maps of Brutal Doom 64 v2.0 (by Sergeant Mark IV) from your own "
             "install and adds them as an extra episode. They are third-party and not included: download Brutal "
             "Doom 64 from ModDB, unzip it, and choose its folder (the patcher finds skins\\bd64mapsV2.pk3).")


class Tooltip:
    """Small hover tip. It never takes focus (no-activate, override-redirect window)."""

    def __init__(self, widgets, text, delay=350):
        self.text, self.delay = text, delay
        self.tip = self.job = None
        for w in widgets:
            w.bind("<Enter>", self._schedule, add="+")
            w.bind("<Leave>", self._hide, add="+")
            w.bind("<ButtonPress>", self._hide, add="+")

    def _schedule(self, ev):
        self._hide()
        self.job = ev.widget.after(self.delay, lambda w=ev.widget: self._show(w))

    def _show(self, w):
        self.job = None
        x = w.winfo_rootx() + 16
        y = w.winfo_rooty() + w.winfo_height() + 4
        t = self.tip = tk.Toplevel(w)
        t.wm_overrideredirect(True)
        try:
            t.wm_attributes("-topmost", True)
        except tk.TclError:
            pass
        t.wm_geometry("+%d+%d" % (x, y))
        tk.Label(t, text=self.text, justify="left", wraplength=360, background="#ffffe0", foreground="#000000",
                 relief="solid", borderwidth=1, padx=6, pady=4).pack()

    def _hide(self, ev=None):
        if self.job:
            try:
                (ev.widget if ev else self.tip).after_cancel(self.job)
            except Exception:
                pass
            self.job = None
        if self.tip:
            self.tip.destroy()
            self.tip = None


class PatcherApp:
    def __init__(self, root, interactive=True):
        self.root = root
        self.interactive = interactive     # False: messages go to stdout instead of dialog boxes
        self.q = queue.Queue()
        self.worker = None
        self.result = None                 # ("ok"|"error", message) after a run
        self.out_auto = True               # output path follows the ROM until the user edits it

        root.title("%s %s" % (TITLE, patch.VERSION))
        root.resizable(True, False)
        root.minsize(560, 0)

        self.rom = tk.StringVar()
        self.out = tk.StringVar()
        self.limewar = tk.BooleanVar(value=True)
        self.bd64 = tk.StringVar()
        self.status = tk.StringVar(value="Choose your Doom 64 (USA) ROM to begin.")
        self.rom_note = tk.StringVar(value="Any byte order (.z64, .v64, .n64). The original USA release is required.")
        self.progress = tk.DoubleVar(value=0)
        self.adv_open = tk.BooleanVar(value=False)

        style = ttk.Style(root)
        style.configure("Big.TButton", font=("TkDefaultFont", 13, "bold"), padding=(10, 10))
        style.configure("Title.TLabel", font=("TkDefaultFont", 14, "bold"))
        style.configure("Bad.TLabel", foreground="#b00020")
        style.configure("Good.TLabel", foreground="#1b7f2a")
        style.configure("Hint.TLabel", foreground="#555555")

        f = self.frame = ttk.Frame(root, padding=14)
        f.grid(sticky="nsew")
        root.columnconfigure(0, weight=1)
        f.columnconfigure(1, weight=1)
        r = 0
        ttk.Label(f, text="Doom 64 Splitscreen", style="Title.TLabel").grid(row=r, column=0, columnspan=3, sticky="w")
        r += 1
        ttk.Label(f, text="Builds the splitscreen + bots multiplayer ROM from your own Doom 64 cartridge dump.",
                  style="Hint.TLabel").grid(row=r, column=0, columnspan=3, sticky="w", pady=(0, 10))

        r += 1
        ttk.Label(f, text="1. Your Doom 64 (USA) ROM").grid(row=r, column=0, columnspan=3, sticky="w")
        r += 1
        self.rom_entry = ttk.Entry(f, textvariable=self.rom)
        self.rom_entry.grid(row=r, column=0, columnspan=2, sticky="ew")
        self.rom_btn = ttk.Button(f, text="Browse...", command=self.browse_rom)
        self.rom_btn.grid(row=r, column=2, sticky="e", padx=(6, 0))
        r += 1
        self.rom_label = ttk.Label(f, textvariable=self.rom_note, style="Hint.TLabel", wraplength=520)
        self.rom_label.grid(row=r, column=0, columnspan=3, sticky="w", pady=(2, 10))

        r += 1
        ttk.Label(f, text="2. Options").grid(row=r, column=0, columnspan=3, sticky="w")
        r += 1
        opt = ttk.Frame(f)
        opt.grid(row=r, column=0, columnspan=3, sticky="w", pady=(2, 10))
        self.lw_check = ttk.Checkbutton(opt, text="LIMEWAR deathmatch levels", variable=self.limewar)
        self.lw_check.pack(side="left")
        self.lw_info = ttk.Label(opt, text=" (i) ", foreground="#1a5fb4", cursor="question_arrow")
        self.lw_info.pack(side="left")
        self.lw_tip = Tooltip([self.lw_check, self.lw_info], patch.LIMEWAR_TOOLTIP)

        r += 1
        ttk.Label(f, text="3. Save the patched ROM as").grid(row=r, column=0, columnspan=3, sticky="w")
        r += 1
        self.out_entry = ttk.Entry(f, textvariable=self.out)
        self.out_entry.grid(row=r, column=0, columnspan=2, sticky="ew")
        self.out_entry.bind("<Key>", lambda e: setattr(self, "out_auto", False))
        self.out_btn = ttk.Button(f, text="Browse...", command=self.browse_out)
        self.out_btn.grid(row=r, column=2, sticky="e", padx=(6, 0))

        r += 1
        self.adv_btn = ttk.Checkbutton(f, text="Advanced", variable=self.adv_open, command=self.toggle_advanced,
                                       style="Toolbutton")
        self.adv_btn.grid(row=r, column=0, sticky="w", pady=(10, 0))
        r += 1
        adv = self.adv = ttk.LabelFrame(f, text="Brutal Doom 64 deathmatch maps (optional)", padding=8)
        adv.columnconfigure(0, weight=1)
        self.bd64_entry = ttk.Entry(adv, textvariable=self.bd64)
        self.bd64_entry.grid(row=0, column=0, sticky="ew")
        ttk.Button(adv, text="Browse...", command=self.browse_bd64).grid(row=0, column=1, padx=(6, 0))
        ttk.Button(adv, text="Clear", command=lambda: self.bd64.set("")).grid(row=0, column=2, padx=(6, 0))
        ttk.Label(adv, text=BD64_HINT, style="Hint.TLabel", wraplength=500, justify="left").grid(
            row=1, column=0, columnspan=3, sticky="w", pady=(6, 2))
        url = ttk.Entry(adv)              # read-only text the user can select and copy; no browser is opened
        url.insert(0, BD64_URL)
        url.configure(state="readonly")
        url.grid(row=2, column=0, columnspan=3, sticky="ew")
        self.bd64_url = url
        self.adv_row = r

        r += 1
        self.patch_btn = ttk.Button(f, text="Patch", style="Big.TButton", command=self.start_patch)
        self.patch_btn.grid(row=r, column=0, columnspan=3, sticky="ew", pady=(14, 8))
        r += 1
        self.bar = ttk.Progressbar(f, variable=self.progress, maximum=100)
        self.bar.grid(row=r, column=0, columnspan=3, sticky="ew")
        r += 1
        self.status_label = ttk.Label(f, textvariable=self.status, wraplength=520, justify="left")
        self.status_label.grid(row=r, column=0, columnspan=3, sticky="w", pady=(4, 0))

        self.rom.trace_add("write", lambda *a: self.root.after_idle(self.rom_changed))
        self.log_lines = []

    # ------------------------------------------------------------------ inputs
    def toggle_advanced(self):
        if self.adv_open.get():
            self.adv.grid(row=self.adv_row, column=0, columnspan=3, sticky="ew", pady=(4, 0))
        else:
            self.adv.grid_remove()

    def browse_rom(self):
        p = filedialog.askopenfilename(parent=self.root, title="Choose your Doom 64 (USA) ROM",
                                       filetypes=[("N64 ROMs", "*.z64 *.v64 *.n64 *.rom *.bin"), ("All files", "*.*")])
        if p:
            self.rom.set(os.path.normpath(p))

    def browse_out(self):
        cur = self.out.get() or (patch.default_output(self.rom.get()) if self.rom.get() else patch.OUT_NAME)
        p = filedialog.asksaveasfilename(parent=self.root, title="Save the patched ROM as",
                                         initialdir=os.path.dirname(cur) or None,
                                         initialfile=os.path.basename(cur), defaultextension=".z64",
                                         filetypes=[("N64 ROM (.z64)", "*.z64"), ("All files", "*.*")])
        if p:
            self.out.set(os.path.normpath(p))
            self.out_auto = False

    def browse_bd64(self):
        p = filedialog.askdirectory(parent=self.root, title="Choose your Brutal Doom 64 folder", mustexist=True)
        if p:
            self.bd64.set(os.path.normpath(p))

    def rom_changed(self):
        path = self.rom.get().strip().strip('"')
        if not path:
            return
        if self.out_auto:
            self.out.set(patch.default_output(path))
        try:
            _, order = patch.check_rom(path)
            self.rom_note.set("Doom 64 (USA), verified (%s byte order). Ready to patch." % order)
            self.rom_label.configure(style="Good.TLabel")
            return True
        except patch.PatchError as ex:
            self.rom_note.set(str(ex))
            self.rom_label.configure(style="Bad.TLabel")
            return False

    # ------------------------------------------------------------------ run
    def set_busy(self, busy):
        state = "disabled" if busy else "normal"
        for w in (self.patch_btn, self.rom_entry, self.rom_btn, self.out_entry, self.out_btn, self.lw_check,
                  self.bd64_entry):
            w.configure(state=state)
        self.patch_btn.configure(text="Patching..." if busy else "Patch")

    def start_patch(self):
        if self.worker and self.worker.is_alive():
            return
        rom = self.rom.get().strip().strip('"')
        out = self.out.get().strip().strip('"') or (patch.default_output(rom) if rom else "")
        bd64 = self.bd64.get().strip().strip('"') or None
        try:
            patch.check_rom(rom)
            patch.check_output(out, rom)
            patch.find_bd64(bd64)
        except patch.PatchError as ex:
            return self.finish("error", str(ex))
        if os.path.exists(out) and self.interactive and not messagebox.askyesno(
                TITLE, "%s already exists.\nReplace it?" % out, parent=self.root):
            return
        self.result = None
        self.log_lines = []
        self.progress.set(0)
        self.set_busy(True)
        self.status.set("Starting...")
        args = (rom, out, self.limewar.get(), bd64)
        self.worker = threading.Thread(target=self._work, args=args, daemon=True)
        self.worker.start()
        self.root.after(100, self.poll)

    def _work(self, rom, out, limewar, bd64):
        try:
            msg = patch.build_rom(rom, out, limewar, bd64, log=lambda t: self.q.put(("log", t)),
                                  progress=lambda v, m: self.q.put(("progress", (v, m))))
            self.q.put(("done", ("ok", msg)))
        except patch.PatchError as ex:
            self.q.put(("done", ("error", str(ex))))
        except Exception:
            self.q.put(("done", ("error", "Unexpected error. Please report it with these details:\n\n"
                                 + traceback.format_exc(limit=6))))

    def poll(self):
        done = None
        while True:
            try:
                kind, val = self.q.get_nowait()
            except queue.Empty:
                break
            if kind == "log":
                self.log_lines.append(val)
            elif kind == "progress":
                v, m = val
                self.progress.set(v)
                if m:
                    self.status.set("%s... %d%%" % (m, v) if v < 100 else m)
            elif kind == "done":
                done = val
        if done:
            self.set_busy(False)
            self.finish(*done)
        else:
            self.root.after(100, self.poll)

    def finish(self, kind, msg):
        self.result = (kind, msg)
        if kind == "ok":
            self.progress.set(100)
            self.status.set("Done. " + msg)
            self.status_label.configure(style="Good.TLabel")
            title, show = "Patched successfully", messagebox.showinfo
        else:
            self.progress.set(0)
            self.status.set("Not patched: " + msg.split("\n")[0])
            self.status_label.configure(style="Bad.TLabel")
            title, show = "Could not patch", messagebox.showerror
        if self.interactive:
            show(title, msg, parent=self.root)
        else:
            print("[%s] %s" % (title, msg))


# ---------------------------------------------------------------------- test hooks (no visible window)

def _headless_root():
    root = tk.Tk()
    root.withdraw()                      # never mapped: nothing appears on screen, focus is never taken
    return root


def describe(app):
    def walk(w, depth=0):
        info = w.grid_info() if w.winfo_manager() == "grid" else {}
        txt = ""
        try:
            txt = w.get() if w.winfo_class() == "TEntry" else w.cget("text")
        except tk.TclError:
            pass
        var = ""
        try:
            tv = "" if w.winfo_class() == "TEntry" else w.cget("textvariable")
            var = (" = %r" % app.root.getvar(str(tv))) if str(tv) else ""
        except tk.TclError:
            pass
        where = " [row %s col %s span %s]" % (info.get("row"), info.get("column"), info.get("columnspan")) if info else ""
        print("%s%s %r%s%s" % ("  " * depth, w.winfo_class(), str(txt)[:70], var[:90], where))
        for c in w.winfo_children():
            walk(c, depth + 1)
    walk(app.frame)
    print("tooltip on %s and %s: %r" % (app.lw_check.cget("text"), app.lw_info.cget("text").strip(), app.lw_tip.text))
    print("LIMEWAR default:", app.limewar.get(), "| BD64 default:", repr(app.bd64.get()),
          "| Advanced open:", app.adv_open.get())


def selftest(rom, out, limewar, bd64):
    root = _headless_root()
    app = PatcherApp(root, interactive=False)
    assert app.lw_tip.text == "Levels by Vio, the romhack author. Eleven unique deathmatch levels converted " \
                              "from Doom 2 to Doom 64.", app.lw_tip.text
    assert app.limewar.get() is True and app.bd64.get() == "" and not app.adv_open.get()
    app.rom.set(rom)
    root.update()                        # runs rom_changed (verification + default output)
    print("ROM check:", app.rom_note.get())
    print("default output:", app.out.get())
    app.out.set(out)
    app.out_auto = False
    app.limewar.set(limewar)
    if bd64:
        app.adv_open.set(True)
        app.toggle_advanced()
        app.bd64.set(bd64)
    app.start_patch()
    last = None
    while app.result is None:
        root.update()
        if app.status.get() != last:
            last = app.status.get()
            print("  status:", last)
        root.after(50)
    print("result:", app.result[0])
    root.destroy()
    return 0 if app.result[0] == "ok" else 1


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    # the one-file Windows .exe is a windowed program: it has no console, so sys.stdout and sys.stderr are None
    # and every print() (the patcher's progress lines, the self-test) would raise. Send them nowhere instead.
    if sys.stdout is None:
        sys.stdout = open(os.devnull, "w")
    if sys.stderr is None:
        sys.stderr = open(os.devnull, "w")
    if tk is None:
        print("tkinter is not available in this Python. Use the console patcher: python patch.py", file=sys.stderr)
        return 1
    if argv[:1] == ["--describe"]:
        root = _headless_root()
        describe(PatcherApp(root, interactive=False))
        root.destroy()
        return 0
    if argv[:1] == ["--selftest"]:
        import argparse
        ap = argparse.ArgumentParser(prog="patcher_gui.py --selftest")
        ap.add_argument("rom")
        ap.add_argument("out")
        ap.add_argument("--no-limewar", action="store_true")
        ap.add_argument("--bd64")
        a = ap.parse_args(argv[1:])
        return selftest(a.rom, a.out, not a.no_limewar, a.bd64)
    if sys.platform == "win32":
        try:
            import ctypes
            ctypes.windll.shcore.SetProcessDpiAwareness(1)   # crisp text on high-DPI screens
        except Exception:
            pass
    root = tk.Tk()
    PatcherApp(root)
    root.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
