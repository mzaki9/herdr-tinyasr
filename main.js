import { View, div, svg } from "gpui-kit";
import { h_flex, v_flex } from "gpui-base";
import { exec, theme, openOverlay, closeOverlay, props, shared, setShared, window as appWindow } from "herdr";

const LANG_KEY = "dictate.lang";
const stop = (_e, cx) => { if (cx && cx.stop_propagation) cx.stop_propagation(); };

const runHelper = (args, timeout) => {
  if (appWindow()?.platform === "windows") {
    const quoted = args.map((a) => `'${String(a).replace(/'/g, "''")}'`).join(" ");
    return exec(
      "powershell",
      ["-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", `& (Join-Path $env:USERPROFILE '.local\\bin\\herdr-tinyasr.ps1') ${quoted}`],
      { timeout }
    );
  }
  return exec(
    "sh",
    ["-c", 'exec "$HOME/.local/bin/herdr-tinyasr" "$@"', "herdr-tinyasr", ...args],
    { timeout }
  );
};

export default class Dictate extends View {
  constructor() {
    super();
    this.role = "bar";
    this.overlayId = null;
    this.popupId = null;
    this.recording = false;
    this.busy = false;
    this.lang = "en";
    this.langs = ["en"];
    this.mode = "clip";
    this.partial = "";
    this.polling = false;
  }

  init(_props, cx) {
    const p = props();
    if (p?.role === "preview") this.role = "preview";
    else if (p?.role === "langs") this.role = "langs";
    else this.role = "bar";
    this.overlayId = p?.overlay ?? null;
    if (Array.isArray(p?.langs) && p.langs.length > 0) this.langs = p.langs;
    if (typeof p?.lang === "string" && p.lang) this.lang = p.lang;

    if (this.role === "preview") {
      this.recording = true;
      this.mode = "live";
      this.startPreviewPoll(cx);
    } else if (this.role === "langs") {
      this.syncStatus(cx);
    } else {
      this.syncStatus(cx);
    }
  }

  applyState(raw) {
    const data = JSON.parse((raw || "{}").trim());
    if (typeof data.recording === "boolean") this.recording = data.recording;
    if (typeof data.lang === "string" && data.lang) {
      this.lang = data.lang;
      if (this.role === "bar") setShared(LANG_KEY, data.lang);
    }
    if (Array.isArray(data.langs) && data.langs.length > 0) this.langs = data.langs;
    if (typeof data.mode === "string") this.mode = data.mode;
    if (typeof data.partial === "string") this.partial = data.partial;
  }

  currentLang() {
    const s = shared(LANG_KEY);
    return (typeof s === "string" && s.length > 0) ? s : this.lang;
  }

  openPreview() {
    if (this.popupId) return;
    this.popupId = openOverlay({
      mod: "dictate",
      props: { role: "preview" },
      kind: "window",
      key: "dictate-preview",
      frame: "none",
      width: 340,
      height: 76,
    });
  }

  closePreview() {
    if (this.popupId) {
      closeOverlay(this.popupId);
      this.popupId = null;
    }
  }

  openLangPicker() {
    if (this.busy || this.recording) return;
    const cols = this.langs.length > 24 ? 6 : 4;
    const rows = Math.max(1, Math.ceil(this.langs.length / cols));
    const w = cols === 6 ? 348 : 248;
    const h = Math.min(460, 48 + rows * 30);
    openOverlay({
      mod: "dictate",
      props: { role: "langs", langs: this.langs, lang: this.currentLang() },
      kind: "popup",
      frame: "none",
      width: w,
      height: h,
      at: "pointer",
    });
  }

  pickLang(code, cx) {
    setShared(LANG_KEY, code);
    this.lang = code;
    cx.spawn(async () => {
      try {
        await runHelper(["set-lang", code], 3000);
      } catch {}
    });
    if (this.overlayId) closeOverlay(this.overlayId);
  }

  startPreviewPoll(cx) {
    if (this.polling) return;
    this.polling = true;
    cx.spawn(async (cx) => {
      try {
        while (this.recording) {
          try {
            const r = await runHelper(["status"], 2000);
            this.applyState(r?.stdout);
            if (!this.recording) break;
            cx.notify();
          } catch {}
          await cx.sleep(220);
        }
      } finally {
        this.polling = false;
        if (this.overlayId) closeOverlay(this.overlayId);
      }
    });
  }

  syncStatus(cx) {
    cx.spawn(async (cx) => {
      try {
        const r = await runHelper(["status"], 3000);
        this.applyState(r?.stdout);
      } catch (e) {
        this.recording = false;
        this.partial = "";
      } finally {
        this.busy = false;
        if (this.role === "bar" && this.recording && this.mode === "live") this.openPreview();
        cx.notify();
      }
    });
  }

  toggleRecord(cx) {
    if (this.busy) return;
    this.busy = true;
    cx.notify();
    cx.spawn(async (cx) => {
      try {
        const r = await runHelper(["toggle"], 65000);
        this.applyState(r?.stdout);
        if (this.recording && this.mode === "live") this.openPreview();
        else this.closePreview();
      } catch (e) {
        try {
          const s = await runHelper(["status"], 3000);
          this.applyState(s?.stdout);
        } catch {}
        if (!this.recording) this.closePreview();
      } finally {
        this.busy = false;
        cx.notify();
      }
    });
  }

  toggleMode(cx) {
    if (this.busy || this.recording) return;
    cx.spawn(async (cx) => {
      try {
        const r = await runHelper(["toggle-mode"], 3000);
        this.applyState(r?.stdout);
      } catch (e) {}
      cx.notify();
    });
  }

  renderPreview() {
    const t = theme();
    const hasText = this.partial.length > 0;
    return v_flex()
      .size_full()
      .px(12)
      .py(10)
      .rounded(10)
      .bg(t.chrome)
      .opacity(0.92)
      .border_1()
      .border_color(t.border)
      .overflow_hidden()
      .justify_end()
      .child(
        div()
          .w_full()
          .text_size(12.5)
          .text_color(hasText ? t.foreground : t.dim)
          .child(hasText ? this.partial : "Listening…")
      );
  }

  renderLangPicker() {
    const t = theme();
    const active = this.currentLang();
    const cols = this.langs.length > 24 ? 6 : 4;
    const rows = [];
    for (let i = 0; i < this.langs.length; i += cols) {
      rows.push(this.langs.slice(i, i + cols));
    }

    return v_flex()
      .size_full()
      .p(10)
      .gap(6)
      .rounded(10)
      .bg(t.chrome)
      .border_1()
      .border_color(t.border)
      .child(
        h_flex()
          .w_full()
          .items_center()
          .justify_between()
          .px(2)
          .child(div().text_size(11).text_color(t.muted).child(`Language (${this.langs.length})`))
          .child(
            div()
              .id("lang-close")
              .px(4)
              .rounded(4)
              .text_size(12)
              .text_color(t.muted)
              .cursor_pointer()
              .hover((s) => s.bg(t.hover).text_color(t.foreground))
              .on_mouse_down("left", stop)
              .on_click(() => { if (this.overlayId) closeOverlay(this.overlayId); })
              .child("×")
          )
      )
      .child(
        v_flex()
          .flex_1()
          .w_full()
          .gap(4)
          .overflow_hidden()
          .children(
            rows.map((row) =>
              h_flex()
                .w_full()
                .gap(4)
                .children(
                  row.map((code) => {
                    const isActive = code === active;
                    return div()
                      .id(`lang-${code}`)
                      .flex_1()
                      .h(26)
                      .flex()
                      .items_center()
                      .justify_center()
                      .rounded(5)
                      .bg(isActive ? t.selected : t.chrome)
                      .text_size(11.5)
                      .text_color(isActive ? t.foreground : t.muted)
                      .cursor_pointer()
                      .hover((s) => s.bg(t.hover).text_color(t.foreground))
                      .on_mouse_down("left", stop)
                      .on_click((_e, cx) => this.pickLang(code, cx))
                      .child(code);
                  })
                )
            )
          )
      );
  }

  renderBar() {
    const t = theme();
    const isRec = this.recording;
    const isBusy = this.busy && isRec;
    const isLive = this.mode === "live";
    const activeLang = this.currentLang();
    const dotCol = isBusy ? t.accent : "#e05252";
    const label = isBusy ? "…" : (isRec ? (isLive ? "Live" : "Rec") : "Dictate");

    return h_flex()
      .size_full()
      .items_center()
      .justify_end()
      .px(10)
      .gap(4)
      .bg(t.chrome)
      .border_t(1)
      .border_color(t.border)
      .child(
        h_flex()
          .id("dictate-toggle")
          .h(20)
          .px(7)
          .gap(5)
          .flex_none()
          .items_center()
          .rounded(5)
          .bg(isRec ? t.selected : t.chrome)
          .text_size(11.5)
          .text_color(isRec ? t.foreground : t.muted)
          .cursor_pointer()
          .hover((s) => s.bg(t.hover).text_color(t.foreground))
          .active((s) => s.bg(t.selected))
          .on_mouse_down("left", stop)
          .on_click((_e, cx) => this.toggleRecord(cx))
          .when(isRec || isBusy, (el) =>
            el.child(div().size(6).rounded(3).flex_none().bg(dotCol))
          )
          .when(!isRec && !isBusy, (el) =>
            el.child(svg("mods/dictate/mic.svg").size(12).flex_none())
          )
          .child(label)
      )
      .child(
        div()
          .id("dictate-mode")
          .h(20)
          .px(5)
          .flex()
          .flex_none()
          .items_center()
          .rounded(4)
          .bg(t.chrome)
          .text_size(11)
          .text_color(isRec ? t.dim : (isLive ? t.foreground : t.muted))
          .when(!isRec && !this.busy, (el) =>
            el.cursor_pointer().hover((s) => s.bg(t.hover).text_color(t.foreground))
          )
          .on_mouse_down("left", stop)
          .on_click((_e, cx) => this.toggleMode(cx))
          .child(isLive ? "live" : "clip")
      )
      .child(
        div()
          .id("dictate-lang")
          .h(20)
          .px(5)
          .flex()
          .flex_none()
          .items_center()
          .rounded(4)
          .bg(t.chrome)
          .text_size(11)
          .text_color(isRec ? t.dim : t.muted)
          .when(!isRec && !this.busy, (el) =>
            el.cursor_pointer().hover((s) => s.bg(t.hover).text_color(t.foreground))
          )
          .on_mouse_down("left", stop)
          .on_click(() => this.openLangPicker())
          .child(activeLang)
      );
  }

  render() {
    if (this.role === "preview") return this.renderPreview();
    if (this.role === "langs") return this.renderLangPicker();
    return this.renderBar();
  }
}
