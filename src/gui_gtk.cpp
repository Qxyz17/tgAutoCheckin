#include "worker.hpp"
#include "scheduler.hpp"
#include "util.hpp"
#include "config.hpp"
#include "qrcodegen.hpp"

#include <gtk/gtk.h>
#include <gdk/gdk.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <memory>
#include <string>
#include <vector>

using namespace tgc;

namespace {

struct GtkApp {
    GtkWidget* window = nullptr;
    GtkWidget* overlay = nullptr;
    GtkWidget* list = nullptr;
    GtkListStore* store = nullptr;
    GtkWidget* targetEntry = nullptr;
    GtkWidget* msgEntry = nullptr;
    GtkWidget* fixedRadio = nullptr;
    GtkWidget* randomRadio = nullptr;
    GtkWidget* startEntry = nullptr;
    GtkWidget* endEntry = nullptr;
    GtkWidget* endRow = nullptr;
    GtkWidget* zoneCombo = nullptr;
    GtkWidget* statusLabel = nullptr;
    GtkWidget* accountLabel = nullptr;
    GtkWidget* nextLabel = nullptr;
    GtkWidget* hintLabel = nullptr;
    GtkWidget* passEntry = nullptr;
    GtkWidget* passBtn = nullptr;
    GtkWidget* logView = nullptr;
    GtkTextBuffer* logBuf = nullptr;
    GtkWidget* qrDialog = nullptr;
    GtkWidget* qrImage = nullptr;
    GtkWidget* qrLabel = nullptr;
    GtkWidget* qrCountLabel = nullptr;
    GtkWidget* toastRevealer = nullptr;
    GtkWidget* toastLabel = nullptr;
    guint toastTimer = 0;

    std::unique_ptr<Worker> worker;
    std::vector<Entry> entries;
    std::vector<ZoneOption> zones;
    int selected = -1;
    bool loading = false;
    std::atomic<bool> dirty{ false };
    bool passwordShown = false;
    size_t lastLogCount = 0;
    std::string lastQrShown;
    guint tickId = 0;
};

GtkApp* g_app = nullptr;

static std::string wide(const std::wstring& w) { return wide_to_utf8(w); }
static std::wstring wstr(const char* s) { return utf8_to_wide(s ? s : ""); }

static GtkWidget* makeLabel(const char* text) {
    GtkWidget* l = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(l), 0.0f);
    return l;
}

static void showToast(const std::string& text) {
    GtkApp* a = g_app;
    if (!a || !a->toastRevealer) return;
    gtk_label_set_text(GTK_LABEL(a->toastLabel), text.c_str());
    gtk_revealer_set_reveal_child(GTK_REVEALER(a->toastRevealer), TRUE);
    if (a->toastTimer) g_source_remove(a->toastTimer);
    a->toastTimer = g_timeout_add(2600, [](gpointer) -> gboolean {
        if (g_app && g_app->toastRevealer) gtk_revealer_set_reveal_child(GTK_REVEALER(g_app->toastRevealer), FALSE);
        if (g_app) g_app->toastTimer = 0;
        return G_SOURCE_REMOVE;
    }, nullptr);
}

static std::wstring plannedText(const Entry& en) {
    if (en.planned_utc == 0) return L"--";
    LocalTime lt{};
    if (!utc_to_zone(en.zone, en.planned_utc, lt)) return L"--";
    wchar_t buf[64];
    std::swprintf(buf, 64, L"%04d-%02d-%02d %02d:%02d", local_year(lt), local_month(lt), local_day(lt), local_hour(lt), local_minute(lt));
    return buf;
}

static std::string entryLine(int index, const Entry& en) {
    std::wstring s = L"[" + std::to_wstring(index + 1) + L"] " + en.target + L"  " + en.message + L"  ";
    if (en.random_time) s += L"随机 " + en.start_time + L"-" + en.end_time;
    else s += L"固定 " + en.start_time;
    s += L"  " + en.zone + L"  下次 " + plannedText(en);
    if (!en.last_send_date.empty()) s += L"  上次 " + en.last_send_date;
    return wide(s);
}

static void updateModeUi(GtkApp* a) {
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->randomRadio))) gtk_widget_show(a->endRow);
    else gtk_widget_hide(a->endRow);
}

static void fillEntryList(GtkApp* a) {
    a->loading = true;
    gtk_list_store_clear(a->store);
    for (int i = 0; i < (int)a->entries.size(); i++) {
        GtkTreeIter it;
        gtk_list_store_append(a->store, &it);
        std::string line = entryLine(i, a->entries[(size_t)i]);
        gtk_list_store_set(a->store, &it, 0, line.c_str(), -1);
    }
    if (!a->entries.empty()) {
        int idx = std::max(0, std::min(a->selected, (int)a->entries.size() - 1));
        GtkTreePath* path = gtk_tree_path_new_from_indices(idx, -1);
        gtk_tree_selection_select_path(GTK_TREE_SELECTION(gtk_tree_view_get_selection(GTK_TREE_VIEW(a->list))), path);
        gtk_tree_path_free(path);
    }
    a->loading = false;
}

static void setEntryText(GtkWidget* e, const std::wstring& text) { gtk_entry_set_text(GTK_ENTRY(e), wide(text).c_str()); }

static std::wstring getEntryText(GtkWidget* e) {
    std::wstring w = wstr(gtk_entry_get_text(GTK_ENTRY(e)));
    while (!w.empty() && (w.front() == L' ' || w.front() == L'\t')) w.erase(w.begin());
    while (!w.empty() && (w.back() == L' ' || w.back() == L'\t')) w.pop_back();
    return w;
}

static void loadEntryToUi(GtkApp* a, int idx) {
    if (idx < 0 || idx >= (int)a->entries.size()) return;
    a->loading = true;
    const Entry& en = a->entries[(size_t)idx];
    setEntryText(a->targetEntry, en.target);
    setEntryText(a->msgEntry, en.message);
    if (en.random_time) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->randomRadio), TRUE);
    else gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->fixedRadio), TRUE);
    setEntryText(a->startEntry, en.start_time);
    setEntryText(a->endEntry, en.end_time);
    for (size_t i = 0; i < a->zones.size(); i++) {
        if (wide_iequals(a->zones[i].key, en.zone)) { gtk_combo_box_set_active(GTK_COMBO_BOX(a->zoneCombo), (int)i); break; }
    }
    updateModeUi(a);
    a->loading = false;
}

static void captureEntryFromUi(GtkApp* a, int idx) {
    if (idx < 0 || idx >= (int)a->entries.size()) return;
    Entry& en = a->entries[(size_t)idx];
    en.target = getEntryText(a->targetEntry);
    en.message = getEntryText(a->msgEntry);
    en.random_time = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->randomRadio));
    en.start_time = getEntryText(a->startEntry);
    en.end_time = en.random_time ? getEntryText(a->endEntry) : en.start_time;
    int zi = gtk_combo_box_get_active(GTK_COMBO_BOX(a->zoneCombo));
    if (zi >= 0 && zi < (int)a->zones.size()) en.zone = a->zones[(size_t)zi].key;
}

static void onSelection(GtkTreeSelection* sel, gpointer) {
    GtkApp* a = g_app;
    if (!a || a->loading) return;
    GtkTreeModel* model = nullptr;
    GtkTreeIter it;
    if (!gtk_tree_selection_get_selected(sel, &model, &it)) return;
    GtkTreePath* path = gtk_tree_model_get_path(model, &it);
    int idx = gtk_tree_path_get_indices(path)[0];
    gtk_tree_path_free(path);
    if (a->selected >= 0 && a->selected != idx) captureEntryFromUi(a, a->selected);
    a->selected = idx;
    loadEntryToUi(a, idx);
}

static bool validateEntries(GtkApp* a) {
    for (const Entry& en : a->entries) {
        if (en.target.empty()) { showToast("目标用户名不能为空"); return false; }
        if (en.message.empty()) { showToast("消息内容不能为空"); return false; }
        int hh = 0, mm = 0;
        if (!parse_time_hhmm(en.start_time, hh, mm)) { showToast("时间格式应为 HH:MM，例如 09:00"); return false; }
        if (en.random_time) {
            int eh = 0, em = 0;
            if (!parse_time_hhmm(en.end_time, eh, em)) { showToast("结束时间格式应为 HH:MM，例如 09:30"); return false; }
            if (eh * 60 + em < hh * 60 + mm) { showToast("结束时间不能早于开始时间"); return false; }
        }
    }
    return true;
}

static void saveFromUi(GtkApp* a) {
    if (!a->worker) return;
    if (a->selected >= 0) captureEntryFromUi(a, a->selected);
    if (a->entries.empty()) {
        Entry en;
        en.id = make_entry_id();
        en.zone = current_zone_key();
        a->entries.push_back(en);
        a->selected = 0;
    }
    if (!validateEntries(a)) return;
    AppConfig cfg = a->worker->configSnapshot();
    cfg.entries = a->entries;
    a->worker->cmdSave(cfg);
    fillEntryList(a);
    loadEntryToUi(a, a->selected);
    showToast("已保存");
}

static void onSave(GtkButton*, gpointer) { if (g_app) saveFromUi(g_app); }

static void onLogin(GtkButton*, gpointer) {
    if (!g_app || !g_app->worker) return;
    g_app->worker->cmdLogin();
}

static void onSendNow(GtkButton*, gpointer) {
    GtkApp* a = g_app;
    if (!a || !a->worker) return;
    if (a->selected >= 0) captureEntryFromUi(a, a->selected);
    if (a->selected >= 0 && a->selected < (int)a->entries.size()) {
        a->worker->cmdSendNow(a->entries[(size_t)a->selected].target, a->entries[(size_t)a->selected].message);
    }
}

static void onAdd(GtkButton*, gpointer) {
    GtkApp* a = g_app;
    if (!a) return;
    if (a->selected >= 0) captureEntryFromUi(a, a->selected);
    Entry en;
    en.id = make_entry_id();
    en.zone = current_zone_key();
    a->entries.push_back(en);
    a->selected = (int)a->entries.size() - 1;
    fillEntryList(a);
    loadEntryToUi(a, a->selected);
}

static void onDelete(GtkButton*, gpointer) {
    GtkApp* a = g_app;
    if (!a || a->entries.empty()) return;
    if (a->selected < 0) a->selected = 0;
    int idx = std::max(0, std::min(a->selected, (int)a->entries.size() - 1));
    a->entries.erase(a->entries.begin() + idx);
    if (a->entries.empty()) {
        Entry en;
        en.id = make_entry_id();
        en.zone = current_zone_key();
        a->entries.push_back(en);
    }
    a->selected = 0;
    fillEntryList(a);
    loadEntryToUi(a, a->selected);
}

static void closeQr(GtkWidget*, gpointer) {
    GtkApp* a = g_app;
    if (!a || !a->qrDialog) return;
    gtk_widget_destroy(a->qrDialog);
    a->qrDialog = nullptr;
    a->qrImage = nullptr;
    a->qrLabel = nullptr;
    a->qrCountLabel = nullptr;
    a->lastQrShown.clear();
}

static GdkPixbuf* makeQrPixbuf(const std::wstring& url) {
    try {
        qrcodegen::QrCode qr = qrcodegen::QrCode::encodeText(wide(url).c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
        int size = qr.getSize();
        int scale = 6;
        int border = 3;
        int total = (size + border * 2) * scale;
        std::vector<uint8_t>* px = new std::vector<uint8_t>((size_t)total * total * 3, 255);
        for (int y = 0; y < size; y++) {
            for (int x = 0; x < size; x++) {
                if (!qr.getModule(x, y)) continue;
                for (int dy = 0; dy < scale; dy++) {
                    for (int dx = 0; dx < scale; dx++) {
                        int px0 = (border + x) * scale + dx;
                        int py0 = (border + y) * scale + dy;
                        size_t off = ((size_t)py0 * total + px0) * 3;
                        (*px)[off] = 0; (*px)[off + 1] = 0; (*px)[off + 2] = 0;
                    }
                }
            }
        }
        return gdk_pixbuf_new_from_data(px->data(), GDK_COLORSPACE_RGB, FALSE, 8, total, total, total * 3,
            [](guchar*, gpointer user) { delete static_cast<std::vector<uint8_t>*>(user); }, px);
    } catch (...) {
        return nullptr;
    }
}

static gboolean onQrDelete(GtkWidget*, GdkEvent*, gpointer) {
    closeQr(nullptr, nullptr);
    return TRUE;
}

static void ensureQrDialog(GtkApp* a) {
    if (a->qrDialog) return;
    GtkWidget* dlg = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(dlg), "扫码登录");
    gtk_window_set_transient_for(GTK_WINDOW(dlg), GTK_WINDOW(a->window));
    gtk_window_set_modal(GTK_WINDOW(dlg), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 380, 480);
    g_signal_connect(dlg, "delete-event", G_CALLBACK(onQrDelete), nullptr);
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_container_set_border_width(GTK_CONTAINER(box), 16);
    a->qrImage = gtk_image_new();
    gtk_box_pack_start(GTK_BOX(box), a->qrImage, TRUE, TRUE, 0);
    a->qrLabel = gtk_label_new("");
    gtk_label_set_selectable(GTK_LABEL(a->qrLabel), TRUE);
    gtk_label_set_line_wrap(GTK_LABEL(a->qrLabel), TRUE);
    gtk_box_pack_start(GTK_BOX(box), a->qrLabel, FALSE, FALSE, 0);
    a->qrCountLabel = gtk_label_new("");
    gtk_box_pack_start(GTK_BOX(box), a->qrCountLabel, FALSE, FALSE, 0);
    GtkWidget* closeBtn = gtk_button_new_with_label("关闭");
    g_signal_connect(closeBtn, "clicked", G_CALLBACK(closeQr), nullptr);
    gtk_box_pack_start(GTK_BOX(box), closeBtn, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(dlg), box);
    a->qrDialog = dlg;
}

static void updateQrDialog(GtkApp* a, const UiSnapshot& s) {
    if (!s.qrVisible) {
        if (a->qrDialog) closeQr(nullptr, nullptr);
        return;
    }
    std::string url = wide(s.qrUrl);
    if (url != a->lastQrShown) {
        if (!a->qrDialog) ensureQrDialog(a);
        gtk_label_set_text(GTK_LABEL(a->qrLabel), url.c_str());
        GdkPixbuf* pb = makeQrPixbuf(s.qrUrl);
        if (pb) {
            gtk_image_set_from_pixbuf(GTK_IMAGE(a->qrImage), pb);
            g_object_unref(pb);
        }
        a->lastQrShown = url;
        gtk_widget_show_all(a->qrDialog);
    }
    if (a->qrDialog && a->qrCountLabel) {
        int left = (int)(s.qrExpires - now_unix_seconds());
        std::string txt = left > 0 ? ("约 " + std::to_string(left) + " 秒后过期") : "二维码已过期，等待刷新";
        gtk_label_set_text(GTK_LABEL(a->qrCountLabel), txt.c_str());
    }
}

static void onPassword(GtkButton*, gpointer) {
    GtkApp* a = g_app;
    if (!a || !a->worker) return;
    const char* pwd = gtk_entry_get_text(GTK_ENTRY(a->passEntry));
    if (pwd && pwd[0]) {
        a->worker->cmdPassword(wstr(pwd));
        gtk_entry_set_text(GTK_ENTRY(a->passEntry), "");
    }
}

static void refreshUi(GtkApp* a) {
    if (!a || !a->worker) return;
    UiSnapshot s = a->worker->snapshot();
    gtk_label_set_text(GTK_LABEL(a->statusLabel), ("状态：" + wide(s.status)).c_str());
    std::string acc = wide(s.loggedIn ? s.account : std::wstring(L"未登录"));
    gtk_label_set_text(GTK_LABEL(a->accountLabel), ("账号：" + acc).c_str());
    std::string next = s.nextSend.empty() ? "--" : wide(s.nextSend);
    gtk_label_set_text(GTK_LABEL(a->nextLabel), ("下次定时：" + next).c_str());

    if (s.log.size() != a->lastLogCount) {
        std::string all;
        size_t start = s.log.size() > 300 ? s.log.size() - 300 : 0;
        for (size_t i = start; i < s.log.size(); i++) { all += wide(s.log[i]); all += "\n"; }
        gtk_text_buffer_set_text(a->logBuf, all.c_str(), -1);
        GtkTextIter end;
        gtk_text_buffer_get_end_iter(a->logBuf, &end);
        GtkTextMark* mark = gtk_text_buffer_get_mark(a->logBuf, "end");
        if (!mark) mark = gtk_text_buffer_create_mark(a->logBuf, "end", &end, FALSE);
        gtk_text_buffer_move_mark(a->logBuf, mark, &end);
        gtk_text_buffer_place_cursor(a->logBuf, &end);
        gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(a->logView), mark);
        a->lastLogCount = s.log.size();
    }

    if (s.passwordNeeded != a->passwordShown) {
        a->passwordShown = s.passwordNeeded;
        gtk_widget_set_sensitive(a->passEntry, a->passwordShown);
        gtk_widget_set_sensitive(a->passBtn, a->passwordShown);
    }
    if (a->passwordShown) {
        std::wstring hint = s.passwordHint.empty() ? std::wstring(L"请输入两步验证密码") : (L"密码提示：" + s.passwordHint);
        gtk_label_set_text(GTK_LABEL(a->hintLabel), wide(hint).c_str());
    } else {
        gtk_label_set_text(GTK_LABEL(a->hintLabel), "两步验证");
    }

    updateQrDialog(a, s);
}

static void onWorkerDirty() {
    if (g_app) g_app->dirty.store(true);
}

static gboolean onTick(gpointer) {
    GtkApp* a = g_app;
    if (!a) return G_SOURCE_REMOVE;
    if (a->dirty.exchange(false)) refreshUi(a);
    return G_SOURCE_CONTINUE;
}

static void destroyApp() {
    GtkApp* a = g_app;
    if (!a) return;
    if (a->tickId) { g_source_remove(a->tickId); a->tickId = 0; }
    if (a->toastTimer) { g_source_remove(a->toastTimer); a->toastTimer = 0; }
    if (a->worker) a->worker->stop();
    g_app = nullptr;
}

static GtkWidget* makeButton(const char* label, GCallback cb) {
    GtkWidget* b = gtk_button_new_with_label(label);
    if (cb) g_signal_connect(b, "clicked", cb, nullptr);
    return b;
}

} // namespace

int main(int argc, char** argv) {
    gtk_init(&argc, &argv);

    GtkCssProvider* css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css,
        ".toast { background-color: rgba(20,20,20,0.88); color: #ffffff; padding: 8px 14px; border-radius: 6px; }", -1, nullptr);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkApp* a = new GtkApp();
    g_app = a;

    a->window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(a->window), "tgAutoCheckin");
    gtk_window_set_default_size(GTK_WINDOW(a->window), 980, 720);
    g_signal_connect(a->window, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer) { destroyApp(); gtk_main_quit(); }), nullptr);

    GtkWidget* root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(root), 12);

    GtkWidget* top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 18);
    a->statusLabel = makeLabel("状态：未连接");
    a->accountLabel = makeLabel("账号：未登录");
    a->nextLabel = makeLabel("下次定时：--");
    gtk_box_pack_start(GTK_BOX(top), a->statusLabel, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(top), a->accountLabel, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(top), a->nextLabel, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), top, FALSE, FALSE, 0);

    GtkWidget* body = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);

    GtkWidget* left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_size_request(left, 300, -1);
    a->store = gtk_list_store_new(1, G_TYPE_STRING);
    a->list = gtk_tree_view_new_with_model(GTK_TREE_MODEL(a->store));
    g_object_unref(a->store);
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(a->list), FALSE);
    GtkCellRenderer* ren = gtk_cell_renderer_text_new();
    g_object_set(ren, "ellipsize", PANGO_ELLIPSIZE_END, nullptr);
    GtkTreeViewColumn* col = gtk_tree_view_column_new_with_attributes("条目", ren, "text", 0, nullptr);
    gtk_tree_view_append_column(GTK_TREE_VIEW(a->list), col);
    GtkWidget* scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(scroll), a->list);
    gtk_box_pack_start(GTK_BOX(left), scroll, TRUE, TRUE, 0);

    GtkWidget* leftBtns = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(leftBtns), makeButton("添加条目", G_CALLBACK(onAdd)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(leftBtns), makeButton("删除条目", G_CALLBACK(onDelete)), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(left), leftBtns, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(body), left, FALSE, FALSE, 0);

    GtkWidget* right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget* grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
    auto addRow = [&](int row, const char* label, GtkWidget* w) {
        gtk_grid_attach(GTK_GRID(grid), makeLabel(label), 0, row, 1, 1);
        gtk_widget_set_hexpand(w, TRUE);
        gtk_grid_attach(GTK_GRID(grid), w, 1, row, 1, 1);
    };
    a->targetEntry = gtk_entry_new();
    a->msgEntry = gtk_entry_new();
    a->startEntry = gtk_entry_new();
    a->endEntry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(a->targetEntry), "@zakadeep_bot");
    gtk_entry_set_placeholder_text(GTK_ENTRY(a->msgEntry), "/checkin");
    gtk_entry_set_placeholder_text(GTK_ENTRY(a->startEntry), "HH:MM");
    gtk_entry_set_placeholder_text(GTK_ENTRY(a->endEntry), "HH:MM");
    addRow(0, "目标用户名", a->targetEntry);
    addRow(1, "消息内容", a->msgEntry);

    GtkWidget* modeBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    a->fixedRadio = gtk_radio_button_new_with_label(nullptr, "固定时间");
    a->randomRadio = gtk_radio_button_new_with_label_from_widget(GTK_RADIO_BUTTON(a->fixedRadio), "范围内随机");
    gtk_box_pack_start(GTK_BOX(modeBox), a->fixedRadio, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(modeBox), a->randomRadio, FALSE, FALSE, 0);
    addRow(2, "发送模式", modeBox);
    addRow(3, "开始时间", a->startEntry);

    a->endRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_pack_start(GTK_BOX(a->endRow), makeLabel("结束时间"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(a->endRow), a->endEntry, TRUE, TRUE, 0);
    gtk_grid_attach(GTK_GRID(grid), a->endRow, 0, 4, 2, 1);
    g_signal_connect(a->randomRadio, "toggled", G_CALLBACK(+[](GtkToggleButton*, gpointer) { if (g_app) updateModeUi(g_app); }), nullptr);
    g_signal_connect(a->fixedRadio, "toggled", G_CALLBACK(+[](GtkToggleButton*, gpointer) { if (g_app) updateModeUi(g_app); }), nullptr);

    a->zoneCombo = gtk_combo_box_text_new();
    addRow(5, "时区", a->zoneCombo);
    gtk_box_pack_start(GTK_BOX(right), grid, FALSE, FALSE, 0);

    GtkWidget* actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(actions), makeButton("保存设置", G_CALLBACK(onSave)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(actions), makeButton("扫码登录", G_CALLBACK(onLogin)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(actions), makeButton("立即发送", G_CALLBACK(onSendNow)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(right), actions, FALSE, FALSE, 0);

    GtkWidget* passBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    a->hintLabel = makeLabel("两步验证");
    a->passEntry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(a->passEntry), "两步验证密码");
    gtk_entry_set_visibility(GTK_ENTRY(a->passEntry), FALSE);
    gtk_widget_set_sensitive(a->passEntry, FALSE);
    a->passBtn = makeButton("提交", G_CALLBACK(onPassword));
    gtk_widget_set_sensitive(a->passBtn, FALSE);
    g_signal_connect(a->passEntry, "activate", G_CALLBACK(onPassword), nullptr);
    gtk_box_pack_start(GTK_BOX(passBox), a->hintLabel, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(passBox), a->passEntry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(passBox), a->passBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(right), passBox, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(body), right, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(root), body, TRUE, TRUE, 0);

    GtkWidget* logScroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(logScroll), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(logScroll, -1, 140);
    a->logView = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(a->logView), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(a->logView), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(a->logView), GTK_WRAP_WORD_CHAR);
    a->logBuf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(a->logView));
    gtk_container_add(GTK_CONTAINER(logScroll), a->logView);
    gtk_box_pack_start(GTK_BOX(root), makeLabel("日志"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), logScroll, FALSE, TRUE, 0);

    GtkWidget* overlay = gtk_overlay_new();
    gtk_container_add(GTK_CONTAINER(overlay), root);
    a->overlay = overlay;
    a->toastRevealer = gtk_revealer_new();
    a->toastLabel = gtk_label_new("");
    gtk_style_context_add_class(gtk_widget_get_style_context(a->toastLabel), "toast");
    gtk_widget_set_halign(a->toastRevealer, GTK_ALIGN_END);
    gtk_widget_set_valign(a->toastRevealer, GTK_ALIGN_START);
    gtk_widget_set_margin_end(a->toastRevealer, 16);
    gtk_widget_set_margin_top(a->toastRevealer, 16);
    gtk_container_add(GTK_CONTAINER(a->toastRevealer), a->toastLabel);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), a->toastRevealer);
    gtk_container_add(GTK_CONTAINER(a->window), overlay);

    a->zones = available_zones();
    for (const auto& z : a->zones) {
        std::string text = wide(z.key) + "  " + wide(z.shortLabel);
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(a->zoneCombo), text.c_str());
    }

    a->worker = std::make_unique<Worker>(nullptr);
    a->worker->setNotifyCallback([] { onWorkerDirty(); });
    AppConfig cfg = a->worker->configSnapshot();
    a->entries = cfg.entries;
    if (a->selected < 0 && !a->entries.empty()) a->selected = 0;

    GtkTreeSelection* sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(a->list));
    g_signal_connect(sel, "changed", G_CALLBACK(onSelection), nullptr);
    fillEntryList(a);
    if (!a->entries.empty()) loadEntryToUi(a, 0);

    gtk_widget_show_all(a->window);
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->randomRadio))) gtk_widget_show(a->endRow);
    else gtk_widget_hide(a->endRow);
    gtk_revealer_set_reveal_child(GTK_REVEALER(a->toastRevealer), FALSE);
    refreshUi(a);

    a->worker->start();
    a->tickId = g_timeout_add(250, onTick, nullptr);

    gtk_main();

    if (a->worker) a->worker->stop();
    delete a;
    g_app = nullptr;
    return 0;
}
