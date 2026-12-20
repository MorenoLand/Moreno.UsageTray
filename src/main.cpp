#include "oauth.h"
#include "credential_store.h"
#include "diagnostics.h"
#include "json_util.h"
#include "platform.h"
#include "usage.h"
#include "svg_icons.h"
#include "update.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_tray.h>
#include <SDL3_ttf/SDL_ttf.h>

#if defined(_WIN32)
#include <windows.h>
#include <dwmapi.h>
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#ifndef DWMWA_COLOR_NONE
#define DWMWA_COLOR_NONE 0xFFFFFFFE
#endif
#ifndef DWMWCP_DONOTROUND
#define DWMWCP_DONOTROUND 1
#endif
#ifdef small
#undef small
#endif
#ifdef near
#undef near
#endif
#ifdef far
#undef far
#endif
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cctype>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <optional>
#include <sstream>
#include <iomanip>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr int kCalloutWidth = 336;
constexpr int kDockWidth = 92;
constexpr int kTailWidth = 10;
constexpr int kCardGap = 8;
constexpr int kPanelWidth = kCalloutWidth + kCardGap + kTailWidth + kDockWidth;
constexpr int kDockPad = 14;
constexpr int kRingSize = 52;
constexpr int kRingSlot = 78;
constexpr int kDockFooter = 50;
constexpr int kCalloutHeight = 168;
constexpr int kCalloutThirdRowHeight = 224;
constexpr int kCalloutSingleRowHeight = 112;
constexpr int kSettingsRowHeight = 52;
constexpr int kSettingsHeader = 78;
constexpr int kSettingsExtra = 288;
constexpr int kSettingsFooter = 56;
constexpr int kFormSheetHeight = 168;
constexpr int kUpdateDialogHeight = 206;
constexpr int kUpdateInstallingHeight = 154;
constexpr int kMeterWindowWidth = 84;
constexpr int kMeterWindowHeight = 76;
constexpr int kTrayIconBaseSize = 16;
constexpr int kDefaultRefreshIntervalSeconds = 300;
constexpr float kDefaultUiScale = 1.0f;
constexpr int kKindCount = 6;
constexpr int kMaxSlots = 10;
constexpr int kProviderCount = kMaxSlots;
constexpr int kCardRadius = 20;
constexpr int kDockRadius = 24;

struct Rect {
    float x = 0;
    float y = 0;
    float w = 0;
    float h = 0;
};

struct ProviderState {
    bool busy = false;
    unsigned long long operation_id = 0;
    bool logged_in = false;
    std::string status = "Not logged in";
    std::string account;
    std::string account_label;
    std::string primary_row = "5 hour";
    std::string secondary_row = "All models";
    std::string tertiary_row = "Requests";
    bool primary_available = true;
    bool secondary_available = true;
    bool tertiary_available = false;
    bool tertiary_shown = false;
    double primary_used = 0;
    double secondary_used = 0;
    double tertiary_used = 0;
    long long primary_reset = 0;
    long long secondary_reset = 0;
    long long tertiary_reset = 0;
    long long reset_refresh_attempted_at = 0;
    long long last_refresh_ms = 0;
    int warm_state = 0;
    long long warm_completed_ms = 0;
    std::string warm_error;
    long long warm_at_ms = 0;
    bool warm_auto = false;
    long long warm_auto_last_ms = 0;
};

struct AppState {
    std::mutex mutex;
    ProviderState providers[kProviderCount];
    bool enabled[kProviderCount] = {true, true, false, false, true, false};
    int slot_kind[kProviderCount] = {0, 1, 2, 3, 4, 5, -1, -1, -1, -1};
    int slot_acct[kProviderCount]{};
    int dock_order[kProviderCount] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    bool listed[kKindCount] = {true, true, true, true, true, true};
    int selected = 0;
};

struct UiState {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_Window* card_window[kProviderCount]{};
    SDL_Renderer* card_renderer[kProviderCount]{};
    SDL_WindowID card_window_id[kProviderCount]{};
    bool card_window_visible[kProviderCount]{};
    float card_local_x[kProviderCount]{};
    int card_window_x[kProviderCount]{};
    int card_window_y[kProviderCount]{};
    int card_window_width[kProviderCount]{};
    int card_window_height[kProviderCount]{};
    SDL_Window* meter_card_window[kProviderCount]{};
    SDL_Renderer* meter_card_renderer[kProviderCount]{};
    SDL_WindowID meter_card_window_id[kProviderCount]{};
    bool meter_card_window_visible[kProviderCount]{};
    int meter_card_window_x[kProviderCount]{};
    int meter_card_window_y[kProviderCount]{};
    int meter_card_window_width[kProviderCount]{};
    int meter_card_window_height[kProviderCount]{};
    Rect card_pin_button[kProviderCount];
    Rect card_warm_button[kProviderCount];
    Rect model_warm_button[kProviderCount];
    SDL_Tray* tray = nullptr;
    SDL_TrayEntry* tray_icon_style_entry = nullptr;
    SDL_Surface* icon = nullptr;
    int tray_main_model = -1;
    int tray_icon_model = -2;
    int tray_icon_percent = -2;
    bool tray_icon_logged = false;
    bool tray_icon_remaining = true;
    bool tray_icon_light = true;
    bool tray_icon_cached_light = false;
    bool window_icon_cached = false;
    TTF_Font* font = nullptr;
    TTF_Font* font_bold = nullptr;
    TTF_Font* font_small = nullptr;
    TTF_Font* font_small_bold = nullptr;
    std::filesystem::path font_path;
    std::filesystem::path font_bold_path;
    float panel_scale = 1.0f;
    float render_scale = 1.0f;
    float font_scale = 0.0f;
    bool visible = false;
    bool pinned = false;
    bool callout_open = true;
    bool settings_open = false;
    bool api_key_mode = false;
    bool schedule_input = false;
    int schedule_slot = -1;
    SDL_Window* schedule_window = nullptr;
    std::string schedule_error;
    std::string schedule_text;
    Rect schedule_box;
    Rect schedule_ok;
    Rect schedule_cancel;
    bool api_input_focused = false;
    bool oauth_code_mode = false;
    bool oauth_code_input_focused = false;
    bool dragging = false;
    bool drag_moved = false;
    int drag_offset_x = 0;
    int drag_offset_y = 0;
    int panel_height = 280;
    int target_height = 280;
    int anchor_bottom = 0;
    int anchor_right = 0;
    long long shown_at_ms = 0;
    std::string api_key_input;
    std::string oauth_code_input;
    OAuthLoginSession oauth_session;
    Rect dock_rect, callout_rect;
    Rect ring_slots[kProviderCount];
    Rect pin_button, gear_button, callout_pin_button;
    Rect model_callout_rect[kProviderCount];
    Rect model_pin_button[kProviderCount];
    bool model_open[kProviderCount]{};
    bool model_pinned[kProviderCount]{};
    bool meter_pinned[kProviderCount]{};
    bool meter_returning[kProviderCount]{};
    bool meter_drop_hover[kProviderCount]{};
    bool meter_card_open[kProviderCount]{};
    float meter_anim[kProviderCount]{};
    float dock_drop_anim[kProviderCount]{};
    int meter_screen_x[kProviderCount]{};
    int meter_screen_y[kProviderCount]{};
    int meter_card_screen_x[kProviderCount]{};
    int meter_card_screen_y[kProviderCount]{};
    float meter_press_x = 0;
    float meter_press_y = 0;
    bool dragging_meter_card = false;
    bool card_raise_pending[kProviderCount]{};
    bool model_detached[kProviderCount]{};
    float model_off_x[kProviderCount]{};
    float model_off_y[kProviderCount]{};
    float model_anim[kProviderCount]{};
    float slot_anim[kProviderCount]{};
    bool show_remaining = true;
    int refresh_interval_seconds = kDefaultRefreshIntervalSeconds;
    int oauth_slot = 3;
    int api_key_slot = 2;
    int dragging_model = -1;
    int reorder_slot = -1;
    int pending_ring = -1;
    int grab_x = 0;
    int grab_y = 0;
    float press_x = 0;
    float press_y = 0;
    float dock_ox = static_cast<float>(kCalloutWidth + kCardGap + kTailWidth);
    float dock_oy = 0;
    float sheet_oy = 0;
    int layout_w = kPanelWidth;
    int dock_anchor_x = 0;
    int dock_anchor_y = 0;
    Rect settings_toggle[kProviderCount];
    Rect settings_action[kProviderCount];
    Rect settings_star[kProviderCount];
    Rect settings_models_tab, settings_preferences_tab;
    Rect settings_add[kKindCount];
    Rect settings_remove[kProviderCount];
    Rect settings_add_kind[kKindCount];
    Rect settings_quit, settings_refresh, settings_fill_toggle;
    Rect settings_refresh_interval;
    Rect settings_scale;
    Rect settings_time_format;
    Rect settings_window_mode;
    Rect settings_refresh_prev, settings_refresh_next;
    Rect settings_scale_prev, settings_scale_next;
    Rect settings_time_prev, settings_time_next;
    Rect settings_window_prev, settings_window_next;
    Rect settings_update_toggle, settings_check_updates;
    Rect settings_animation_toggle, settings_tray_icon_mode;
    Rect update_yes, update_later, update_ignore;
    bool confirm_open = false;
    int confirm_index = -1;
    Rect confirm_cancel, confirm_delete;
    Rect api_input, api_ok, api_browser, api_cancel;
    Rect oauth_code_input_box, oauth_code_ok, oauth_code_cancel;
    float used_anim[kProviderCount]{};
    float ring_time = 0;
    float hover_anim[kProviderCount]{};
    float reorder_anim[kProviderCount]{};
    float gear_hot = 0;
    float pin_hot = 0;
    float left_anim = 0;
    float card_y_anim = 0;
    float draw_opacity = 1.0f;
    float ui_scale = kDefaultUiScale;
    bool use_24_hour = false;
    int settings_tab = 0;
    bool animations_enabled = true;
    bool always_on_top = true;
    bool update_check_enabled = true;
    bool update_dialog_open = false;
    bool update_ignore_checked = false;
    bool update_installing = false;
    double update_progress = 0;
    std::string update_error;
    std::string update_ignored_version;
    std::string update_version;
    std::string update_sha256;
    std::string update_release_url;
    std::string update_asset_url;
    int hover_ring = -1;
    bool gear_hovered = false;
    bool pin_hovered = false;
    bool prev_global_down = false;
    bool click_armed = false;
    bool settings_target = false;
    float settings_anim = 0;
    bool drag_layout_ready = false;
    bool preserving_pinned_cards = false;
    float pinned_screen_x[kProviderCount]{};
    float pinned_screen_y[kProviderCount]{};
    SDL_BlendMode premul = SDL_BLENDMODE_BLEND;
};

AppState g_app;
UiState g_ui;
std::atomic_bool g_quit{false};
std::atomic_bool g_show_requested{false};
std::atomic_bool g_tray_toggle_requested{false};
std::atomic_bool g_refresh_requested{false};
std::atomic_bool g_warm_requested{false};

struct UpdateCheckState {
    std::mutex mutex;
    bool in_flight = false;
    bool complete = false;
    bool manual = false;
    std::optional<UpdateInfo> info;
};

UpdateCheckState g_update_check;

struct UpdateInstallState {
    std::mutex mutex;
    bool in_flight = false;
    bool complete = false;
    double progress = 0;
    std::filesystem::path staged;
    std::string error;
};

UpdateInstallState g_update_install;

constexpr float kUiScaleOptions[] = {0.75f, 0.85f, 1.0f, 1.15f, 1.3f, 1.5f};

int layout_width() {
    return std::max(kDockWidth, g_ui.layout_w);
}
int panel_width_px() { return static_cast<int>(std::round(layout_width() * g_ui.panel_scale)); }
int panel_height_px() { return static_cast<int>(std::round(g_ui.panel_height * g_ui.panel_scale)); }

float window_panel_scale() {
#if defined(__APPLE__)
    return g_ui.ui_scale;
#else
    SDL_Rect bounds{};
    SDL_DisplayID display = SDL_GetDisplayForWindow(g_ui.window);
    float resolution_scale = display && SDL_GetDisplayBounds(display, &bounds) ? std::clamp(static_cast<float>(bounds.h) / 1440.0f, 1.0f, 1.5f) : 1.0f;
    return std::max(SDL_GetWindowDisplayScale(g_ui.window), resolution_scale) * g_ui.ui_scale;
#endif
}

void window_to_logical(float wx, float wy, float* lx, float* ly) {
    if (!g_ui.renderer || !SDL_RenderCoordinatesFromWindow(g_ui.renderer, wx, wy, lx, ly)) {
        *lx = wx / std::max(0.01f, g_ui.panel_scale);
        *ly = wy / std::max(0.01f, g_ui.panel_scale);
    }
}

void event_logical(SDL_Event& event, float* x, float* y) {
    SDL_ConvertEventToRenderCoordinates(g_ui.renderer, &event);
    if (event.type == SDL_EVENT_MOUSE_MOTION) {
        *x = event.motion.x;
        *y = event.motion.y;
    } else {
        *x = event.button.x;
        *y = event.button.y;
    }
}

float approach(float value, float target, float dt, float rate = 14.0f) {
    float t = 1.0f - std::exp(-rate * dt);
    return value + (target - value) * t;
}

float smooth_transition(float value) {
    value = std::clamp(value, 0.0f, 1.0f);
    return value * value * (3.0f - 2.0f * value);
}

float model_transition_progress(int index) {
    return smooth_transition(g_ui.model_anim[index]);
}

long long now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

bool valid_ui_scale(float value) {
    for (float option : kUiScaleOptions) if (std::abs(value - option) < 0.001f) return true;
    return false;
}

float next_ui_scale(float current) {
    constexpr int count = static_cast<int>(sizeof(kUiScaleOptions) / sizeof(kUiScaleOptions[0]));
    for (int i = 0; i < count; ++i) if (std::abs(current - kUiScaleOptions[i]) < 0.001f) return kUiScaleOptions[(i + 1) % count];
    return kDefaultUiScale;
}

float previous_ui_scale(float current) {
    constexpr int count = static_cast<int>(sizeof(kUiScaleOptions) / sizeof(kUiScaleOptions[0]));
    for (int i = 0; i < count; ++i) if (std::abs(current - kUiScaleOptions[i]) < 0.001f) return kUiScaleOptions[(i + count - 1) % count];
    return kDefaultUiScale;
}

std::string ui_scale_label(float value) {
    return std::to_string(static_cast<int>(std::lround(value * 100.0f))) + "%";
}

int kind_of(int slot) {
    if (slot < 0 || slot >= kMaxSlots) return -1;
    return g_app.slot_kind[slot];
}

int acct_of(int slot) {
    if (slot < 0 || slot >= kMaxSlots) return 0;
    return g_app.slot_acct[slot];
}

bool slot_live(int slot) {
    return kind_of(slot) >= 0;
}

bool slot_shown(int slot) {
    int kind = kind_of(slot);
    if (kind < 0) return false;
    if (slot < kKindCount && !g_app.listed[kind]) return false;
    return g_app.enabled[slot];
}

int collect_visible(int* out) {
    int n = 0;
    bool enabled[kProviderCount]{};
    int order[kProviderCount]{};
    int kinds[kProviderCount]{};
    bool listed[kKindCount]{};
    {
        std::lock_guard<std::mutex> lock(g_app.mutex);
        for (int i = 0; i < kProviderCount; ++i) {
            enabled[i] = g_app.enabled[i];
            order[i] = g_app.dock_order[i];
            kinds[i] = g_app.slot_kind[i];
        }
        for (int i = 0; i < kKindCount; ++i) listed[i] = g_app.listed[i];
    }
    for (int k = 0; k < kProviderCount; ++k) {
        int i = order[k];
        if (i < 0 || i >= kProviderCount) continue;
        int kind = kinds[i];
        bool fading = g_ui.slot_anim[i] > 0.02f;
        if ((!enabled[i] && !fading) || kind < 0) continue;
        if (!fading && i < kKindCount && !listed[kind]) continue;
        if (g_ui.meter_pinned[i] && !g_ui.meter_returning[i] && !fading) continue;
        if (out) out[n] = i;
        ++n;
    }
    return n;
}

void swap_dock_order(int a, int b) {
    if (a == b) return;
    std::lock_guard<std::mutex> lock(g_app.mutex);
    int pa = -1, pb = -1;
    for (int i = 0; i < kProviderCount; ++i) {
        if (g_app.dock_order[i] == a) pa = i;
        if (g_app.dock_order[i] == b) pb = i;
    }
    if (pa < 0 || pb < 0) return;
    std::swap(g_app.dock_order[pa], g_app.dock_order[pb]);
}

void insert_meter_at_dock_y(int index, float y) {
    int visible[kProviderCount];
    int count = collect_visible(visible);
    int before = -1, after = -1;
    float cursor = g_ui.dock_oy + kDockPad;
    for (int k = 0; k < count; ++k) {
        int slot = visible[k];
        if (slot == index || g_ui.meter_pinned[slot]) continue;
        if (y < cursor + kRingSlot * 0.5f) { before = slot; break; }
        after = slot;
        cursor += kRingSlot;
    }
    std::lock_guard<std::mutex> lock(g_app.mutex);
    int from = -1, target = -1;
    for (int k = 0; k < kProviderCount; ++k) { if (g_app.dock_order[k] == index) from = k; if (g_app.dock_order[k] == (before >= 0 ? before : after)) target = k; }
    if (from < 0 || target < 0) return;
    if (before >= 0 && from < target) --target;
    if (before < 0 && from > target) ++target;
    for (int k = from; k < target; ++k) g_app.dock_order[k] = g_app.dock_order[k + 1];
    for (int k = from; k > target; --k) g_app.dock_order[k] = g_app.dock_order[k - 1];
    g_app.dock_order[target] = index;
}

int slot_at_dock_y(float y) {
    int vis[kProviderCount];
    int n = collect_visible(vis);
    if (n <= 0) return -1;
    float local = y - g_ui.dock_oy - static_cast<float>(kDockPad);
    int idx = static_cast<int>(std::floor(local / static_cast<float>(kRingSlot)));
    idx = std::clamp(idx, 0, n - 1);
    return vis[idx];
}

const char* kind_key(int kind) {
    if (kind == 5) return "opencode";
    if (kind == 4) return "grok";
    if (kind == 3) return "gemini";
    if (kind == 2) return "glm";
    return kind == 1 ? "anthropic" : "openai";
}

const char* provider_key(int index) {
    return kind_key(kind_of(index));
}

std::string store_key(int slot) {
    int kind = kind_of(slot);
    int acct = acct_of(slot);
    if (kind < 0) return "";
    if (acct <= 0) return kind_key(kind);
    return std::string(kind_key(kind)) + "_" + std::to_string(acct);
}

const char* provider_label(int index) {
    int kind = kind_of(index);
    if (kind == 5) return "OpenCode Go";
    if (kind == 4) return "Grok";
    if (kind == 3) return "Gemini";
    if (kind == 2) return "GLM";
    return kind == 1 ? "Claude" : "GPT";
}

bool gpt_weekly_window(const RateWindow& window) {
    if (window.limit_window_seconds > 0) return window.limit_window_seconds >= 24 * 60 * 60;
    return window.reset_at > now_ms() / 1000 + 24 * 60 * 60;
}

const char* gpt_row_label(const RateWindow& window, const char* fallback) {
    if (!window.available) return fallback;
    return gpt_weekly_window(window) ? "Weekly" : "5 hour";
}

const char* primary_row_label(int index) {
    int kind = kind_of(index);
    if (kind == 5) return "5 hour";
    if (kind == 4) return "Grok CLI";
    if (kind == 2) return "5 hour";
    if (kind == 3) return "5 hour";
    if (kind == 0) return "5 hour";
    return "Current session";
}

const char* secondary_row_label(int index) {
    int kind = kind_of(index);
    if (kind == 5) return "Weekly";
    if (kind == 4) return "Grok Bot";
    if (kind == 2) return "Requests";
    if (kind == 3) return "Weekly";
    if (kind == 0) return "Weekly";
    return "All models";
}

const char* tertiary_row_label(int index) {
    return kind_of(index) == 5 ? "Monthly" : "Requests";
}

SDL_Color provider_accent(int index) {
    int kind = kind_of(index);
    if (kind == 1) return SDL_Color{232, 114, 42, 255};
    if (kind == 2) return SDL_Color{45, 212, 191, 255};
    if (kind == 3) return SDL_Color{168, 139, 250, 255};
    if (kind == 5) return SDL_Color{107, 143, 255, 255};
    if (kind == 4) return SDL_Color{236, 236, 239, 255};
    return SDL_Color{232, 232, 234, 255};
}

bool provider_has_auth(int index) {
    std::string store = store_key(index);
    int kind = kind_of(index);
    if (kind == 2 || kind == 5) return load_api_key_provider(store).has_value() || load_credentials_provider(store).has_value();
    return load_credentials_provider(store).has_value();
}

std::string trim_copy(std::string value) {
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), [](unsigned char c) { return !std::isspace(c); }));
    value.erase(std::find_if(value.rbegin(), value.rend(), [](unsigned char c) { return !std::isspace(c); }).base(), value.end());
    return value;
}

int selected_provider() {
    std::lock_guard<std::mutex> lock(g_app.mutex);
    return g_app.selected;
}

std::string pretty_plan(std::string plan) {
    if (plan == "prolite") return "Pro";
    if (plan.empty()) return "unknown";
    plan[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(plan[0])));
    return plan;
}

bool contains(Rect r, float x, float y) {
    return x >= r.x && x <= r.x + r.w && y >= r.y && y <= r.y + r.h;
}

float dock_x() {
    return g_ui.dock_ox;
}

float snap_off_x() {
    return -static_cast<float>(kCalloutWidth + kCardGap + kTailWidth);
}

float snap_callout_x() {
    return g_ui.dock_ox + snap_off_x();
}
int dock_height();
int settings_height();
int sheet_height();

bool left_sheet_open() {
    return g_ui.settings_open || g_ui.api_key_mode || g_ui.oauth_code_mode || g_ui.confirm_open || g_ui.update_dialog_open;
}

void request_settings(bool open) {
    g_ui.settings_target = open;
    if (open) g_ui.settings_open = true;
}

bool valid_refresh_interval(int seconds) {
    return seconds == 30 || seconds == 45 || seconds == 60 || seconds == 300 || seconds == 900 || seconds == 1800 || seconds == 3600;
}

int next_refresh_interval(int current) {
    constexpr int options[] = {30, 45, 60, 300, 900, 1800, 3600};
    constexpr int count = static_cast<int>(sizeof(options) / sizeof(options[0]));
    for (int i = 0; i < count; ++i) if (options[i] == current) return options[(i + 1) % count];
    return kDefaultRefreshIntervalSeconds;
}

int previous_refresh_interval(int current) {
    constexpr int options[] = {30, 45, 60, 300, 900, 1800, 3600};
    constexpr int count = static_cast<int>(sizeof(options) / sizeof(options[0]));
    for (int i = 0; i < count; ++i) if (options[i] == current) return options[(i + count - 1) % count];
    return kDefaultRefreshIntervalSeconds;
}

std::string refresh_interval_label(int seconds) {
    if (seconds < 60) return std::to_string(seconds) + " sec";
    return std::to_string(seconds / 60) + " min";
}

void sync_callout_open() {
    g_ui.callout_open = false;
    for (int i = 0; i < kProviderCount; ++i) if (g_ui.model_open[i]) g_ui.callout_open = true;
}

bool any_model_pinned_open() {
    for (int i = 0; i < kProviderCount; ++i) if (g_ui.model_open[i] && g_ui.model_pinned[i]) return true;
    return false;
}

bool model_is_snapped(int index) {
    return g_ui.model_open[index] && !g_ui.model_pinned[index] && !g_ui.model_detached[index] && !g_ui.meter_pinned[index];
}

double display_percent(double used) {
    double value = g_ui.show_remaining ? 100.0 - used : used;
    return std::clamp(value, 0.0, 100.0);
}
bool session_inactive(int index, double used, long long reset) { return kind_of(index) >= 0 && kind_of(index) <= 3 && (reset <= now_ms() / 1000 || (kind_of(index) == 3 && used <= 0.0)); }
bool auto_warm_session_inactive(int index, double used, long long reset, long long now_seconds) {
    int kind = kind_of(index);
    return (kind >= 0 && kind <= 3 && (reset <= now_seconds || (kind == 3 && used <= 0.0))) || (kind == 5 && reset > 0 && reset <= now_seconds);
}

int callout_height_for(const ProviderState& state) {
    if (state.tertiary_shown) return kCalloutThirdRowHeight;
    return state.primary_available && state.secondary_available ? kCalloutHeight : kCalloutSingleRowHeight;
}

int callout_height_for(int index) {
    if (index < 0 || index >= kProviderCount) return kCalloutHeight;
    std::lock_guard<std::mutex> lock(g_app.mutex);
    return callout_height_for(g_app.providers[index]);
}

float ring_cy_for(int index) {
    int vis[kProviderCount];
    int n = collect_visible(vis);
    for (int k = 0; k < n; ++k) {
        if (vis[k] == index) return g_ui.dock_oy + static_cast<float>(kDockPad + k * kRingSlot + kRingSize * 0.5f);
    }
    return g_ui.dock_oy + static_cast<float>(kDockPad + kRingSize * 0.5f);
}

float snap_off_y(int index) {
    float h = static_cast<float>(callout_height_for(index));
    float y = ring_cy_for(index) - g_ui.dock_oy - h * 0.5f;
    float maxy = std::max(0.0f, static_cast<float>(dock_height()) - h);
    return std::clamp(y, 0.0f, maxy);
}

float snap_callout_y(int index) {
    return g_ui.dock_oy + snap_off_y(index);
}

bool callout_floating(int index) {
    return g_ui.dragging_model == index || g_ui.model_pinned[index] || g_ui.model_detached[index];
}

float callout_x_for(int index) {
    if (callout_floating(index)) return g_ui.dock_ox + g_ui.model_off_x[index];
    return snap_callout_x();
}

float callout_y_for(int index) {
    if (callout_floating(index)) return g_ui.dock_oy + g_ui.model_off_y[index];
    return snap_callout_y(index);
}

void left_card_geom(float* y, float* h) {
    bool sheet = left_sheet_open();
    *h = sheet ? static_cast<float>(sheet_height()) : static_cast<float>(callout_height_for(selected_provider()));
    if (sheet) {
        *y = g_ui.sheet_oy;
        return;
    }
    *y = callout_y_for(selected_provider());
}

int enabled_count() {
    return collect_visible(nullptr);
}

bool any_meter_pinned() {
    for (int i = 0; i < kProviderCount; ++i) if (g_ui.meter_pinned[i]) return true;
    return false;
}

int dock_height() {
    int visible[kProviderCount];
    int n = collect_visible(visible);
    float slots = 0.0f;
    for (int k = 0; k < n; ++k) { int i = visible[k]; slots += std::clamp(g_ui.meter_pinned[i] ? g_ui.dock_drop_anim[i] : g_ui.slot_anim[i], 0.0f, 1.0f); }
    if (n < 1 && !any_meter_pinned()) slots = 1.0f;
    return kDockPad + static_cast<int>(std::ceil(slots * kRingSlot)) + kDockFooter;
}

int extra_slot_count() {
    int n = 0;
    for (int i = kKindCount; i < kMaxSlots; ++i) if (kind_of(i) >= 0) ++n;
    return n;
}

int listed_kind_count() {
    int n = 0;
    for (int i = 0; i < kKindCount; ++i) if (g_app.listed[i]) ++n;
    return n;
}

int hidden_kind_count() {
    return kKindCount - listed_kind_count();
}

int settings_height() {
    if (g_ui.settings_tab == 0) {
        int rows = listed_kind_count() + extra_slot_count();
        int add = hidden_kind_count() > 0 ? 44 : 0;
        return kSettingsHeader + rows * kSettingsRowHeight + add + kSettingsFooter + 8;
    }
    return kSettingsHeader + 334 + 16 + 42;
}

int sheet_height() {
    if (g_ui.update_dialog_open) return g_ui.update_installing ? kUpdateInstallingHeight : kUpdateDialogHeight;
    return g_ui.api_key_mode || g_ui.oauth_code_mode ? kFormSheetHeight : settings_height();
}

std::tm localtime_portable(std::time_t t) {
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &t);
#else
    localtime_r(&t, &local);
#endif
    return local;
}

std::string format_reset_phrase(long long reset_at) {
    if (reset_at <= 0) return "";
    std::time_t now = static_cast<std::time_t>(now_ms() / 1000);
    std::time_t reset = static_cast<std::time_t>(reset_at);
    long long delta = static_cast<long long>(reset) - static_cast<long long>(now);
    if (delta <= 0) return "Resetting";
    if (delta < 2 * 3600) {
        int minutes = static_cast<int>((delta + 59) / 60);
        return "Resets in " + std::to_string(std::max(1, minutes)) + " min";
    }
    std::tm local = localtime_portable(reset);
    std::ostringstream out;
    out << "Resets " << std::put_time(&local, "%a, ");
    if (local.tm_mday < 10) out << local.tm_mday;
    else out << std::put_time(&local, "%d");
    out << std::put_time(&local, g_ui.use_24_hour ? " %b at %H:%M" : " %b at %I:%M%p");
    if (g_ui.use_24_hour) return out.str();
    std::string result = out.str();
    if (auto time = result.find(" at 0"); time != std::string::npos) result.erase(time + 4, 1);
    auto am = result.find("AM");
    if (am != std::string::npos) result.replace(am, 2, "a");
    auto pm = result.find("PM");
    if (pm != std::string::npos) result.replace(pm, 2, "p");
    return result;
}

bool over_click_target(float x, float y) {
    if (g_ui.api_key_mode) {
        return contains(g_ui.api_input, x, y) || contains(g_ui.api_ok, x, y) || contains(g_ui.api_cancel, x, y);
    }
    if (g_ui.oauth_code_mode) {
        return contains(g_ui.oauth_code_input_box, x, y) || contains(g_ui.oauth_code_ok, x, y) || contains(g_ui.oauth_code_cancel, x, y);
    }
    if (g_ui.confirm_open) return contains(g_ui.confirm_delete, x, y) || contains(g_ui.confirm_cancel, x, y);
    if (g_ui.update_dialog_open) return contains(g_ui.update_yes, x, y) || contains(g_ui.update_later, x, y) || contains(g_ui.update_ignore, x, y);
    if (contains(g_ui.pin_button, x, y) || contains(g_ui.gear_button, x, y) || contains(g_ui.callout_pin_button, x, y)) return true;
    for (int i = 0; i < kProviderCount; ++i) {
        if (contains(g_ui.ring_slots[i], x, y) || contains(g_ui.model_pin_button[i], x, y) || contains(g_ui.model_warm_button[i], x, y)) return true;
    }
    if (g_ui.settings_open) {
        if (contains(g_ui.settings_models_tab, x, y) || contains(g_ui.settings_preferences_tab, x, y) || contains(g_ui.settings_animation_toggle, x, y) || contains(g_ui.settings_tray_icon_mode, x, y)) return true;
        for (int i = 0; i < kProviderCount; ++i) {
            if (contains(g_ui.settings_toggle[i], x, y) || contains(g_ui.settings_action[i], x, y) || contains(g_ui.settings_star[i], x, y)) return true;
        }
        return contains(g_ui.settings_quit, x, y) || contains(g_ui.settings_refresh, x, y) || contains(g_ui.settings_fill_toggle, x, y) || contains(g_ui.settings_refresh_interval, x, y) || contains(g_ui.settings_scale, x, y) || contains(g_ui.settings_time_format, x, y) || contains(g_ui.settings_window_mode, x, y) || contains(g_ui.settings_update_toggle, x, y) || contains(g_ui.settings_check_updates, x, y) || contains(g_ui.callout_rect, x, y);
    }
    return false;
}

bool over_widget(float x, float y) {
    if (contains(g_ui.dock_rect, x, y)) return true;
    if (left_sheet_open() && g_ui.left_anim > 0.05f && contains(g_ui.callout_rect, x, y)) return true;
    for (int i = 0; i < kProviderCount; ++i) {
        if (g_ui.model_open[i] && g_ui.left_anim > 0.05f && contains(g_ui.model_callout_rect[i], x, y)) return true;
    }
    return false;
}

SDL_HitTestResult SDLCALL hit_test(SDL_Window*, const SDL_Point* area, void*) {
    float lx = 0, ly = 0;
    window_to_logical(static_cast<float>(area->x), static_cast<float>(area->y), &lx, &ly);
    return over_click_target(lx, ly) ? SDL_HITTEST_NORMAL : SDL_HITTEST_DRAGGABLE;
}

void fill_surface_rect(SDL_Surface* surface, SDL_Rect rect, Uint32 color) {
    SDL_FillSurfaceRect(surface, &rect, color);
}

void fill_surface_round(SDL_Surface* surface, int width, int height, int radius, Uint32 value) {
    SDL_Rect middle{radius, 0, width - radius * 2, height};
    SDL_Rect body{0, radius, width, height - radius * 2};
    fill_surface_rect(surface, middle, value);
    fill_surface_rect(surface, body, value);
    for (int y = 0; y < radius; ++y) {
        float dy = static_cast<float>(radius - y) - 0.5f;
        int dx = static_cast<int>(std::sqrt(std::max(0.0f, static_cast<float>(radius * radius) - dy * dy)));
        SDL_Rect top{radius - dx, y, width - (radius - dx) * 2, 1};
        SDL_Rect bottom{radius - dx, height - y - 1, width - (radius - dx) * 2, 1};
        fill_surface_rect(surface, top, value);
        fill_surface_rect(surface, bottom, value);
    }
}

void fill_surface_round_rect(SDL_Surface* surface, SDL_Rect rect, int radius, Uint32 value) {
    SDL_Rect middle{rect.x + radius, rect.y, rect.w - radius * 2, rect.h};
    SDL_Rect body{rect.x, rect.y + radius, rect.w, rect.h - radius * 2};
    fill_surface_rect(surface, middle, value);
    fill_surface_rect(surface, body, value);
    for (int y = 0; y < radius; ++y) {
        float dy = static_cast<float>(radius - y) - 0.5f;
        int dx = static_cast<int>(std::sqrt(std::max(0.0f, static_cast<float>(radius * radius) - dy * dy)));
        SDL_Rect top{rect.x + radius - dx, rect.y + y, rect.w - (radius - dx) * 2, 1};
        SDL_Rect bottom{rect.x + radius - dx, rect.y + rect.h - y - 1, rect.w - (radius - dx) * 2, 1};
        fill_surface_rect(surface, top, value);
        fill_surface_rect(surface, bottom, value);
    }
}

int px(float value) { return static_cast<int>(std::round(value * g_ui.panel_scale)); }

void update_window_shape() {
#if defined(_WIN32)
    return;
#else
    if (!g_ui.window) return;
    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(g_ui.window, &pw, &ph);
    if (pw < 8 || ph < 8) {
        pw = panel_width_px();
        ph = panel_height_px();
    }
    SDL_Surface* shape = SDL_CreateSurface(pw, ph, SDL_PIXELFORMAT_RGBA32);
    if (!shape) return;
    SDL_ClearSurface(shape, 0, 0, 0, 0);
    Uint32 on = SDL_MapSurfaceRGBA(shape, 255, 255, 255, 255);
    float sx = static_cast<float>(pw) / static_cast<float>(std::max(1, layout_width()));
    float sy = static_cast<float>(ph) / static_cast<float>(std::max(1, g_ui.panel_height));
    auto SX = [&](float v) { return static_cast<int>(std::lround(v * sx)); };
    auto SY = [&](float v) { return static_cast<int>(std::lround(v * sy)); };
    auto add_card = [&](float x, float y, float h, bool tail) {
        SDL_Rect card{SX(x), SY(y), std::max(1, SX(static_cast<float>(kCalloutWidth))), std::max(1, SY(h))};
        fill_surface_round_rect(shape, card, std::max(1, SX(static_cast<float>(kCardRadius))), on);
        if (!tail) return;
        float cy = y + h * 0.5f;
        bool tail_right = g_ui.dock_ox + static_cast<float>(kDockWidth) * 0.5f >= x + static_cast<float>(kCalloutWidth) * 0.5f;
        int tail_w = std::max(1, SX(static_cast<float>(kTailWidth + kCardGap)));
        int mid = SY(cy);
        for (int i = 0; i < tail_w; ++i) {
            int spread = std::max(1, SY(7.0f) - i * SY(7.0f) / tail_w);
            int tx = tail_right ? SX(x + static_cast<float>(kCalloutWidth)) - 1 + i : SX(x) - i - 1;
            SDL_Rect sliver{tx, mid - spread, 1, spread * 2};
            fill_surface_rect(shape, sliver, on);
        }
    };
    int dock_h = dock_height();
    SDL_Rect dock{SX(dock_x()), SY(g_ui.dock_oy), std::max(1, SX(static_cast<float>(kDockWidth))), std::max(1, SY(static_cast<float>(dock_h)))};
    fill_surface_round_rect(shape, dock, std::max(1, SX(static_cast<float>(kDockRadius))), on);
    if (left_sheet_open()) {
        float card_y = g_ui.sheet_oy, card_h = static_cast<float>(sheet_height());
        add_card(snap_callout_x(), card_y, card_h, true);
    }
    SDL_SetWindowShape(g_ui.window, shape);
    SDL_DestroySurface(shape);
#endif
}

void close_fonts() {
    if (g_ui.font_small_bold) { TTF_CloseFont(g_ui.font_small_bold); g_ui.font_small_bold = nullptr; }
    if (g_ui.font_small) { TTF_CloseFont(g_ui.font_small); g_ui.font_small = nullptr; }
    if (g_ui.font_bold) { TTF_CloseFont(g_ui.font_bold); g_ui.font_bold = nullptr; }
    if (g_ui.font) { TTF_CloseFont(g_ui.font); g_ui.font = nullptr; }
}

bool load_fonts_for_scale(float scale) {
    close_fonts();
    float point_size = std::max(15.0f, std::round(15.0f * scale));
    float small_size = std::max(11.0f, std::round(11.0f * scale));
    g_ui.font = TTF_OpenFont(g_ui.font_path.string().c_str(), point_size);
    g_ui.font_bold = TTF_OpenFont(g_ui.font_bold_path.string().c_str(), point_size);
    g_ui.font_small = TTF_OpenFont(g_ui.font_path.string().c_str(), small_size);
    g_ui.font_small_bold = TTF_OpenFont(g_ui.font_bold_path.string().c_str(), small_size);
    g_ui.font_scale = scale;
    return g_ui.font != nullptr;
}

void update_render_metrics(bool reload_fonts = true) {
    if (!g_ui.window || !g_ui.renderer) return;
    SDL_SetRenderLogicalPresentation(g_ui.renderer, layout_width(), g_ui.panel_height, SDL_LOGICAL_PRESENTATION_STRETCH);

    int ww = 0, wh = 0, rw = 0, rh = 0;
    SDL_GetWindowSize(g_ui.window, &ww, &wh);
    SDL_GetRenderOutputSize(g_ui.renderer, &rw, &rh);
    float sx = ww > 0 ? static_cast<float>(rw) / static_cast<float>(ww) : 1.0f;
    float sy = wh > 0 ? static_cast<float>(rh) / static_cast<float>(wh) : sx;
    g_ui.render_scale = std::max(1.0f, std::max(sx, sy));
    if (reload_fonts && !g_ui.font_path.empty() && std::abs(g_ui.render_scale - g_ui.font_scale) > 0.05f) {
        load_fonts_for_scale(g_ui.render_scale);
    }
}

int wanted_panel_height() {
    int dock = dock_height() + static_cast<int>(std::ceil(g_ui.dock_oy));
    if (g_ui.settings_open || g_ui.api_key_mode || g_ui.oauth_code_mode || g_ui.update_dialog_open) return std::max(dock, sheet_height() + static_cast<int>(std::ceil(g_ui.sheet_oy)));
    return dock;
}

bool usable_bounds_for_point(int x, int y, SDL_Rect* usable) {
#if defined(_WIN32)
    POINT win_point{x, y};
    HMONITOR monitor = MonitorFromPoint(win_point, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    if (monitor && GetMonitorInfoW(monitor, &info)) {
        usable->x = info.rcWork.left;
        usable->y = info.rcWork.top;
        usable->w = info.rcWork.right - info.rcWork.left;
        usable->h = info.rcWork.bottom - info.rcWork.top;
        if (usable->w > 0 && usable->h > 0) return true;
    }
#endif
    SDL_Point point{x, y};
    SDL_DisplayID display = SDL_GetDisplayForPoint(&point);
    return display && SDL_GetDisplayUsableBounds(display, usable);
}

void clamp_window_to_usable(const SDL_Rect& usable, int width, int height, int* x, int* y) {
    if (width <= usable.w) *x = std::clamp(*x, usable.x, usable.x + usable.w - width);
    else *x = usable.x;
    if (height <= usable.h) *y = std::clamp(*y, usable.y, usable.y + usable.h - height);
    else *y = usable.y;
}

void anchor_current_bottom() {
    int wx = 0;
    int wy = 0;
    SDL_GetWindowPosition(g_ui.window, &wx, &wy);
    g_ui.anchor_bottom = wy + panel_height_px();
}

void set_target_height(int height, bool immediate = false) {
    if (g_ui.visible && g_ui.anchor_bottom <= 0) anchor_current_bottom();
    int old_w = panel_width_px();
    g_ui.target_height = height;
    if (!immediate) {
        SDL_SetWindowSize(g_ui.window, panel_width_px(), panel_height_px());
        SDL_SyncWindow(g_ui.window);
        update_render_metrics();
        int new_w = panel_width_px();
        if (g_ui.visible && new_w != old_w) {
            int wx = 0, wy = 0;
            SDL_GetWindowPosition(g_ui.window, &wx, &wy);
            SDL_SetWindowPosition(g_ui.window, wx + old_w - new_w, wy);
            SDL_SyncWindow(g_ui.window);
        }
        update_window_shape();
        return;
    }
    g_ui.panel_height = height;
    SDL_SetWindowSize(g_ui.window, panel_width_px(), panel_height_px());
    SDL_SyncWindow(g_ui.window);
    update_render_metrics();
    if (g_ui.anchor_bottom > 0) {
        int wx = 0, wy = 0;
        SDL_GetWindowPosition(g_ui.window, &wx, &wy);
        SDL_SetWindowPosition(g_ui.window, wx, g_ui.anchor_bottom - panel_height_px());
        SDL_SyncWindow(g_ui.window);
    }
    update_window_shape();
}

void reassert_window_z_order(SDL_Window* window) {
#if defined(_WIN32)
    if (!window || !g_ui.always_on_top) return;
    HWND hwnd = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    if (!hwnd || !IsWindowVisible(hwnd)) return;
    if (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) {
        RECT bounds{};
        if (!GetWindowRect(hwnd, &bounds)) return;
        bool obscured = false;
        for (HWND above = GetWindow(hwnd, GW_HWNDPREV); above; above = GetWindow(above, GW_HWNDPREV)) {
            if (!IsWindowVisible(above) || IsIconic(above)) continue;
            DWORD process_id = 0;
            GetWindowThreadProcessId(above, &process_id);
            if (process_id == GetCurrentProcessId()) continue;
            DWORD cloaked = 0;
            if (SUCCEEDED(DwmGetWindowAttribute(above, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) continue;
            RECT other{}, overlap{};
            if (GetWindowRect(above, &other) && IntersectRect(&overlap, &bounds, &other)) { obscured = true; break; }
        }
        if (!obscured) return;
    }
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
#else
    (void)window;
#endif
}

void apply_window_mode() {
    if (g_ui.window) {
        SDL_SetWindowAlwaysOnTop(g_ui.window, g_ui.always_on_top);
        reassert_window_z_order(g_ui.window);
    }
    for (int i = 0; i < kProviderCount; ++i) if (g_ui.card_window[i]) {
        SDL_SetWindowAlwaysOnTop(g_ui.card_window[i], g_ui.always_on_top);
        SDL_SetWindowFocusable(g_ui.card_window[i], !g_ui.always_on_top);
        reassert_window_z_order(g_ui.card_window[i]);
    }
    for (int i = 0; i < kProviderCount; ++i) if (g_ui.meter_card_window[i]) {
        SDL_SetWindowAlwaysOnTop(g_ui.meter_card_window[i], g_ui.always_on_top);
        SDL_SetWindowFocusable(g_ui.meter_card_window[i], !g_ui.always_on_top);
        reassert_window_z_order(g_ui.meter_card_window[i]);
    }
}

void capture_dock_anchor() {
    if (!g_ui.window) return;
    int wx = 0, wy = 0;
    SDL_GetWindowPosition(g_ui.window, &wx, &wy);
    g_ui.dock_anchor_x = wx + static_cast<int>(std::round(g_ui.dock_ox * g_ui.panel_scale));
    g_ui.dock_anchor_y = wy + static_cast<int>(std::round(g_ui.dock_oy * g_ui.panel_scale));
}

void capture_pinned_card_positions() {
    float scale = std::max(0.01f, g_ui.panel_scale);
    for (int i = 0; i < kProviderCount; ++i) {
        if (!g_ui.model_open[i] || !g_ui.model_pinned[i]) continue;
        g_ui.pinned_screen_x[i] = static_cast<float>(g_ui.dock_anchor_x) + g_ui.model_off_x[i] * scale;
        g_ui.pinned_screen_y[i] = static_cast<float>(g_ui.dock_anchor_y) + g_ui.model_off_y[i] * scale;
    }
    g_ui.preserving_pinned_cards = true;
}

void preserve_pinned_card_positions() {
    if (!g_ui.preserving_pinned_cards) return;
    float scale = std::max(0.01f, g_ui.panel_scale);
    for (int i = 0; i < kProviderCount; ++i) {
        if (!g_ui.model_open[i] || !g_ui.model_pinned[i]) continue;
        g_ui.model_off_x[i] = (g_ui.pinned_screen_x[i] - static_cast<float>(g_ui.dock_anchor_x)) / scale;
        g_ui.model_off_y[i] = (g_ui.pinned_screen_y[i] - static_cast<float>(g_ui.dock_anchor_y)) / scale;
    }
}

void draw_panel();
void sync_card_windows();
void draw_card_windows();
void begin_card_drag(int index);
void end_card_drag(int index);
void handle_card_mouse_down(int index, float x, float y);
void handle_card_mouse_up(int index);
int card_index_for_window(SDL_WindowID window_id);
void card_event_logical(int index, SDL_Event event, float* x, float* y, SDL_Renderer* renderer = nullptr);
void toggle_model_pin(int index);
void sync_tray_icon();
void save_layout();

void apply_layout() {
    float scale = std::max(0.01f, g_ui.panel_scale);
    int dsx = g_ui.dock_anchor_x;
    int dsy = g_ui.dock_anchor_y;
    int dw = std::max(1, static_cast<int>(std::lround(static_cast<float>(kDockWidth) * scale)));
    int dh = std::max(1, static_cast<int>(std::lround(static_cast<float>(dock_height()) * scale)));
    int left = dsx, top = dsy, right = dsx + dw, bottom = dsy + dh;
    SDL_Rect usable{};
    bool has_usable = usable_bounds_for_point(dsx, dsy, &usable);
    int sheet_y = dsy;
    auto include = [&](int x, int y, int w, int h) {
        left = std::min(left, x);
        top = std::min(top, y);
        right = std::max(right, x + w);
        bottom = std::max(bottom, y + h);
    };
    if (left_sheet_open()) {
        int cw = static_cast<int>(std::lround(static_cast<float>(kCalloutWidth + kTailWidth) * scale));
        int ch = static_cast<int>(std::lround(static_cast<float>(sheet_height()) * scale));
        if (has_usable) {
            if (ch <= usable.h) sheet_y = std::clamp(dsy, usable.y, usable.y + usable.h - ch);
            else sheet_y = usable.y;
        }
        include(dsx + static_cast<int>(std::lround(snap_off_x() * scale)), sheet_y, cw, ch);
    }
    bottom = std::max(bottom, dsy + dh);
    right = std::max(right, dsx + dw);
    if (has_usable) {
        int width = right - left;
        int height = bottom - top;
        if (width <= usable.w) {
            left = std::clamp(left, usable.x, usable.x + usable.w - width);
            right = left + width;
        } else {
            left = usable.x;
            right = usable.x + usable.w;
        }
        if (height <= usable.h) {
            top = std::clamp(top, usable.y, usable.y + usable.h - height);
            bottom = top + height;
        } else {
            top = usable.y;
            bottom = usable.y + usable.h;
        }
    }
    int extra_left = dsx - left;
    int extra_top = dsy - top;
    g_ui.dock_ox = static_cast<float>(extra_left) / scale;
    g_ui.dock_oy = static_cast<float>(extra_top) / scale;
    g_ui.sheet_oy = left_sheet_open() ? static_cast<float>(sheet_y - top) / scale : g_ui.dock_oy;
    g_ui.layout_w = std::max(kDockWidth, static_cast<int>(std::lround(static_cast<float>(right - left) / scale)));
    int height = std::max(dock_height() + static_cast<int>(std::lround(g_ui.dock_oy)), static_cast<int>(std::lround(static_cast<float>(bottom - top) / scale)));
    g_ui.target_height = height;
    g_ui.panel_height = height;
    if (!g_ui.window) return;
    SDL_SetWindowSize(g_ui.window, panel_width_px(), panel_height_px());
    SDL_SetWindowPosition(g_ui.window, left, top);
    SDL_SyncWindow(g_ui.window);
    g_ui.anchor_bottom = top + panel_height_px();
    update_render_metrics();
    update_window_shape();
    sync_card_windows();
    if (g_ui.visible) draw_panel();
}

void apply_ui_scale() {
    if (!g_ui.window) return;
    float next = window_panel_scale();
    if (std::abs(next - g_ui.panel_scale) < 0.001f) return;
    capture_pinned_card_positions();
    g_ui.panel_scale = next;
    preserve_pinned_card_positions();
    set_target_height(wanted_panel_height(), true);
    apply_layout();
}

void close_menus() {
    request_settings(false);
    g_ui.confirm_open = false;
    g_ui.confirm_index = -1;
    g_ui.update_dialog_open = false;
    g_ui.update_ignore_checked = false;
    for (int i = 0; i < kProviderCount; ++i) {
        if (g_ui.meter_card_open[i] && !g_ui.model_pinned[i]) g_ui.meter_card_open[i] = false;
        if (g_ui.model_open[i] && !g_ui.model_pinned[i]) {
            g_ui.model_open[i] = false;
            g_ui.model_detached[i] = false;
        }
    }
    sync_callout_open();
    apply_layout();
}

void show_panel() {
    if (g_ui.update_installing) return;
    g_show_requested = false;
    capture_pinned_card_positions();
    g_ui.visible = true;
    g_ui.shown_at_ms = now_ms();
    g_ui.settings_open = false;
    g_ui.settings_target = false;
    g_ui.settings_anim = 0;
    g_ui.confirm_open = false;
    g_ui.confirm_index = -1;
    g_ui.update_dialog_open = false;
    g_ui.update_ignore_checked = false;
    g_ui.callout_open = false;
    g_ui.dock_ox = 0;
    g_ui.dock_oy = 0;
    g_ui.sheet_oy = 0;
    g_ui.layout_w = kDockWidth;
    for (int i = 0; i < kProviderCount; ++i) {
        if (g_ui.model_pinned[i]) {
            g_ui.model_open[i] = true;
            g_ui.card_raise_pending[i] = true;
            g_ui.callout_open = true;
        } else {
            g_ui.model_open[i] = false;
            g_ui.model_detached[i] = false;
        }
    }
    g_ui.prev_global_down = true;
    g_ui.panel_height = wanted_panel_height();
    g_ui.target_height = g_ui.panel_height;
    SDL_SetWindowSize(g_ui.window, panel_width_px(), panel_height_px());
    SDL_SyncWindow(g_ui.window);
    update_render_metrics();
    float mx = 0, my = 0;
    SDL_GetGlobalMouseState(&mx, &my);
    g_ui.anchor_bottom = static_cast<int>(my) - static_cast<int>(std::round(12 * g_ui.panel_scale));
    int window_x = static_cast<int>(mx) - panel_width_px() + static_cast<int>(std::round(20 * g_ui.panel_scale));
    int window_y = g_ui.anchor_bottom - panel_height_px();
    {
        SDL_Rect usable{};
        if (usable_bounds_for_point(static_cast<int>(std::round(mx)), static_cast<int>(std::round(my)), &usable)) clamp_window_to_usable(usable, panel_width_px(), panel_height_px(), &window_x, &window_y);
    }
    SDL_SetWindowPosition(g_ui.window, window_x, window_y);
    capture_dock_anchor();
    preserve_pinned_card_positions();
    g_ui.preserving_pinned_cards = false;
    SDL_ShowWindow(g_ui.window);
    SDL_RaiseWindow(g_ui.window);
    apply_layout();
    SDL_ShowWindow(g_ui.window);
    SDL_RaiseWindow(g_ui.window);
}

void hide_panel() {
    if (g_ui.api_key_mode || g_ui.oauth_code_mode) return;
    if (g_ui.update_installing) return;
    g_ui.update_dialog_open = false;
    g_ui.update_ignore_checked = false;
    if (g_ui.pinned) {
        request_settings(false);
        for (int i = 0; i < kProviderCount; ++i) {
            if (g_ui.meter_card_open[i] && !g_ui.model_pinned[i]) g_ui.meter_card_open[i] = false;
            if (g_ui.model_open[i] && !g_ui.model_pinned[i]) {
                g_ui.model_open[i] = false;
                g_ui.model_detached[i] = false;
            }
        }
        sync_callout_open();
        apply_layout();
        return;
    }
    g_ui.visible = false;
    g_ui.callout_open = false;
    request_settings(false);
    for (int i = 0; i < kProviderCount; ++i) if (!g_ui.model_pinned[i]) {
        g_ui.meter_card_open[i] = false;
        g_ui.model_open[i] = false;
        g_ui.model_detached[i] = false;
    }
    SDL_HideWindow(g_ui.window);
    sync_card_windows();
}

void toggle_panel_from_tray() {
    if (!g_ui.visible) {
        show_panel();
        return;
    }
    bool pinned = g_ui.pinned;
    g_ui.pinned = false;
    hide_panel();
    g_ui.pinned = pinned;
}

void polish_tool_window(SDL_Window* window) {
#if defined(_WIN32)
    if (!window) return;
    HWND hwnd = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    if (!hwnd) return;
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    ex |= WS_EX_TOOLWINDOW;
    ex &= ~WS_EX_APPWINDOW;
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
#else
    (void)window;
#endif
}

void polish_native_window() {
#if defined(_WIN32)
#ifndef DWMWA_CAPTION_COLOR
#define DWMWA_CAPTION_COLOR 35
#endif
    polish_tool_window(g_ui.window);
    HWND hwnd = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(g_ui.window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    if (!hwnd) return;
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    ex |= WS_EX_TOOLWINDOW;
    ex &= ~(WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_APPWINDOW);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
    COLORREF border = RGB(18, 18, 20);
    DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &border, sizeof(border));
    DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &border, sizeof(border));
    int corners = DWMWCP_DONOTROUND;
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
    SDL_SetWindowFocusable(g_ui.window, true);
#endif
}

void tick_ui(float dt) {
    if (g_ui.animations_enabled) g_ui.ring_time += dt;
    else g_ui.ring_time = 0;
    if (g_ui.ring_time > 100000.0f) g_ui.ring_time = 0;
    double used[kProviderCount]{};
    bool logged[kProviderCount]{};
    bool shown[kProviderCount]{};
    {
        std::lock_guard<std::mutex> lock(g_app.mutex);
        for (int i = 0; i < kProviderCount; ++i) {
            logged[i] = g_app.providers[i].logged_in;
            if (g_app.providers[i].warm_state == 2 && now_ms() - g_app.providers[i].warm_completed_ms >= 2400) g_app.providers[i].warm_state = 0;
            used[i] = logged[i] ? g_app.providers[i].primary_used : 0;
            int kind = g_app.slot_kind[i];
        shown[i] = g_app.enabled[i] && kind >= 0 && (i >= kKindCount || g_app.listed[kind]) && (!g_ui.meter_pinned[i] || g_ui.meter_returning[i] || g_ui.meter_drop_hover[i]);
        }
    }
    for (int i = 0; i < kProviderCount; ++i) {
        g_ui.used_anim[i] = g_ui.animations_enabled ? approach(g_ui.used_anim[i], static_cast<float>(used[i]), dt, 10.0f) : static_cast<float>(used[i]);
        g_ui.hover_anim[i] = g_ui.animations_enabled ? approach(g_ui.hover_anim[i], g_ui.hover_ring == i ? 1.0f : 0.0f, dt, 16.0f) : (g_ui.hover_ring == i ? 1.0f : 0.0f);
        g_ui.slot_anim[i] = g_ui.animations_enabled ? approach(g_ui.slot_anim[i], shown[i] ? 1.0f : 0.0f, dt, 14.0f) : (shown[i] ? 1.0f : 0.0f);
        bool drop_target = g_ui.meter_drop_hover[i] || g_ui.meter_returning[i];
        g_ui.dock_drop_anim[i] = g_ui.animations_enabled ? approach(g_ui.dock_drop_anim[i], drop_target ? 1.0f : 0.0f, dt, 10.0f) : (drop_target ? 1.0f : 0.0f);
        g_ui.meter_anim[i] = g_ui.animations_enabled ? approach(g_ui.meter_anim[i], g_ui.meter_pinned[i] && !g_ui.meter_returning[i] ? 1.0f : 0.0f, dt, 14.0f) : (g_ui.meter_pinned[i] && !g_ui.meter_returning[i] ? 1.0f : 0.0f);
        g_ui.reorder_anim[i] = g_ui.animations_enabled ? approach(g_ui.reorder_anim[i], g_ui.reorder_slot == i ? 1.0f : 0.0f, dt, 18.0f) : (g_ui.reorder_slot == i ? 1.0f : 0.0f);
    }
    g_ui.gear_hot = g_ui.animations_enabled ? approach(g_ui.gear_hot, g_ui.gear_hovered ? 1.0f : 0.0f, dt, 16.0f) : (g_ui.gear_hovered ? 1.0f : 0.0f);
    g_ui.pin_hot = g_ui.animations_enabled ? approach(g_ui.pin_hot, (g_ui.pin_hovered || g_ui.pinned) ? 1.0f : 0.0f, dt, 16.0f) : ((g_ui.pin_hovered || g_ui.pinned) ? 1.0f : 0.0f);
    bool relayout = false;
    for (int i = 0; i < kProviderCount; ++i) {
        float prev = g_ui.model_anim[i];
        g_ui.model_anim[i] = g_ui.animations_enabled ? approach(g_ui.model_anim[i], g_ui.model_open[i] ? 1.0f : 0.0f, dt, 11.0f) : (g_ui.model_open[i] ? 1.0f : 0.0f);
        if (!g_ui.model_open[i] && g_ui.model_anim[i] < 0.02f) {
            g_ui.model_detached[i] = false;
            if (prev >= 0.02f) relayout = true;
        }
        if (g_ui.meter_pinned[i] && g_ui.meter_returning[i] && g_ui.meter_anim[i] < 0.02f && g_ui.dock_drop_anim[i] > 0.98f) {
            g_ui.slot_anim[i] = g_ui.dock_drop_anim[i];
            g_ui.meter_pinned[i] = false;
            g_ui.meter_returning[i] = false;
            g_ui.meter_drop_hover[i] = false;
            g_ui.dock_drop_anim[i] = 0.0f;
            g_ui.meter_screen_x[i] = 0;
            g_ui.meter_screen_y[i] = 0;
            relayout = true;
        }
    }
    if (relayout) apply_layout();
    if (g_ui.oauth_code_mode) {
        int index = g_ui.oauth_slot;
        bool done = false;
        {
            std::lock_guard<std::mutex> lock(g_app.mutex);
            done = g_app.providers[index].logged_in && !g_app.providers[index].busy;
        }
        if (done) {
            g_ui.oauth_code_mode = false;
            g_ui.oauth_code_input_focused = false;
            g_ui.oauth_code_input.clear();
            SDL_StopTextInput(g_ui.window);
            set_target_height(wanted_panel_height());
        }
    }
    bool left = left_sheet_open();
    for (int i = 0; i < kProviderCount; ++i) if (g_ui.model_anim[i] > 0.02f) left = true;
    g_ui.left_anim = g_ui.animations_enabled ? approach(g_ui.left_anim, left ? 1.0f : 0.0f, dt, 13.0f) : (left ? 1.0f : 0.0f);
    bool sheet_target = g_ui.settings_target || g_ui.api_key_mode || g_ui.oauth_code_mode || g_ui.confirm_open || g_ui.update_dialog_open;
    g_ui.settings_anim = g_ui.animations_enabled ? approach(g_ui.settings_anim, sheet_target ? 1.0f : 0.0f, dt, 13.0f) : (sheet_target ? 1.0f : 0.0f);
    if (!sheet_target && g_ui.settings_open && g_ui.settings_anim < 0.02f) g_ui.settings_open = false;
    float target_y = 0, target_h = 0;
    left_card_geom(&target_y, &target_h);
    if (g_ui.left_anim < 0.05f) g_ui.card_y_anim = target_y;
    else g_ui.card_y_anim = g_ui.animations_enabled ? approach(g_ui.card_y_anim, target_y, dt, 12.0f) : target_y;
}

int ring_index_at(float x, float y) {
    for (int i = 0; i < kProviderCount; ++i) if (contains(g_ui.ring_slots[i], x, y)) return i;
    return -1;
}

void update_hover(float x, float y) {
    g_ui.hover_ring = ring_index_at(x, y);
    g_ui.gear_hovered = contains(g_ui.gear_button, x, y);
    g_ui.pin_hovered = contains(g_ui.pin_button, x, y);
}

bool global_point_in_window(SDL_Window* window, float x, float y) {
    if (!window) return false;
    int wx = 0, wy = 0, ww = 0, wh = 0;
    SDL_GetWindowPosition(window, &wx, &wy);
    SDL_GetWindowSize(window, &ww, &wh);
    return x >= static_cast<float>(wx) && x < static_cast<float>(wx + ww) && y >= static_cast<float>(wy) && y < static_cast<float>(wy + wh);
}

bool global_point_over_owned_window(float x, float y) {
    if (g_ui.visible && global_point_in_window(g_ui.window, x, y)) return true;
    for (int i = 0; i < kProviderCount; ++i) {
        if (g_ui.card_window_visible[i] && global_point_in_window(g_ui.card_window[i], x, y)) return true;
        if (g_ui.meter_card_window_visible[i] && global_point_in_window(g_ui.meter_card_window[i], x, y)) return true;
    }
    return false;
}

void poll_dismiss() {
    float gx = 0, gy = 0;
    bool down = (SDL_GetGlobalMouseState(&gx, &gy) & SDL_BUTTON_LMASK) != 0;
    bool pressed = down && !g_ui.prev_global_down;
    g_ui.prev_global_down = down;
    if (g_ui.dragging || g_ui.dragging_model >= 0 || g_ui.reorder_slot >= 0 || g_ui.click_armed) return;
    if (g_ui.visible && now_ms() - g_ui.shown_at_ms < 800) return;
    if (!pressed) return;
    if (global_point_over_owned_window(gx, gy)) return;
    hide_panel();
}

void refresh_usage_async_for(int provider_index, bool force = false) {
    unsigned long long operation_id;
    {
        std::lock_guard<std::mutex> lock(g_app.mutex);
        auto& state = g_app.providers[provider_index];
        if (state.busy) return;
        long long now = now_ms();
        long long now_seconds = now / 1000;
        long long expired_reset = 0;
        if (state.primary_reset > 0 && state.primary_reset <= now_seconds) expired_reset = std::max(expired_reset, state.primary_reset);
        if (state.secondary_reset > 0 && state.secondary_reset <= now_seconds) expired_reset = std::max(expired_reset, state.secondary_reset);
        bool expired_refresh = expired_reset > 0 && state.reset_refresh_attempted_at != expired_reset;
        if (!force && !expired_refresh && state.last_refresh_ms > 0 && now - state.last_refresh_ms < static_cast<long long>(g_ui.refresh_interval_seconds) * 1000) return;
        if (expired_refresh) state.reset_refresh_attempted_at = expired_reset;
        operation_id = ++state.operation_id;
        state.busy = true;
        state.status = "Refreshing " + std::string(provider_label(provider_index)) + "...";
    }

    std::thread([provider_index, operation_id] {
        try {
            UsageInfo info = fetch_usage_with_auth_provider(store_key(provider_index));
            std::lock_guard<std::mutex> lock(g_app.mutex);
            auto& state = g_app.providers[provider_index];
            if (state.operation_id != operation_id) return;
            state.logged_in = true;
            std::string plan = pretty_plan(info.plan_type);
            int kind = kind_of(provider_index);
            if (kind == 1) {
                state.account = "Claude";
                state.account_label = "Claude";
            } else if (kind == 2) {
                state.account = "GLM API key";
                state.account_label = "GLM";
            } else if (kind == 5) {
                state.account = "OpenCode Go";
                state.account_label = plan.empty() || plan == "unknown" ? "OpenCode Go" : plan;
            } else if (kind == 3) {
                state.account = info.email.empty() ? "Gemini" : info.email;
                state.account_label = "Gemini";
            } else if (kind == 4) {
                state.account = info.email.empty() ? (plan.empty() || plan == "unknown" ? "Grok" : plan) : info.email + " (" + plan + ")";
                state.account_label = plan.empty() || plan == "unknown" ? "Grok" : plan;
            } else {
                state.account = info.email.empty() ? plan : info.email + " (" + plan + ")";
                state.account_label = plan.empty() ? "GPT" : plan;
            }
            state.primary_row = primary_row_label(provider_index);
            state.secondary_row = secondary_row_label(provider_index);
            if (kind == 0) {
                state.primary_row = gpt_row_label(info.primary, "5 hour");
                state.secondary_row = gpt_row_label(info.secondary, "Weekly");
            }
            state.tertiary_row = tertiary_row_label(provider_index);
            state.primary_available = info.primary.available;
            state.secondary_available = info.secondary.available;
            state.tertiary_available = info.tertiary.available;
            state.tertiary_shown = kind == 5 && info.tertiary.available;
            state.primary_used = std::clamp(info.primary.used_percent, 0.0, 100.0);
            state.secondary_used = std::clamp(info.secondary.used_percent, 0.0, 100.0);
            state.tertiary_used = std::clamp(info.tertiary.used_percent, 0.0, 100.0);
            state.primary_reset = info.primary.reset_at;
            state.secondary_reset = info.secondary.reset_at;
            state.tertiary_reset = info.tertiary.reset_at;
            if (!state.primary_available && state.secondary_available) {
                state.primary_available = true;
                state.secondary_available = false;
                state.primary_row = state.secondary_row;
                state.primary_used = state.secondary_used;
                state.primary_reset = state.secondary_reset;
            }
            state.status = "Updated";
            state.last_refresh_ms = now_ms();
            state.busy = false;
            diagnostics_log("provider refresh success provider=" + std::string(provider_key(provider_index)) + " primary_row=" + state.primary_row + " secondary_row=" + state.secondary_row + " primary_used=" + std::to_string(state.primary_used) + " secondary_used=" + std::to_string(state.secondary_used));
        } catch (const std::exception& e) {
            std::lock_guard<std::mutex> lock(g_app.mutex);
            auto& state = g_app.providers[provider_index];
            if (state.operation_id != operation_id) return;
            state.logged_in = provider_has_auth(provider_index);
            state.status = e.what();
            state.busy = false;
            diagnostics_log("provider refresh error provider=" + std::string(provider_key(provider_index)) + " message=" + e.what());
        }
    }).detach();
}

std::string compact_code(std::string value) {
    value.erase(std::remove_if(value.begin(), value.end(), [](unsigned char c) { return std::isspace(c); }), value.end());
    return value;
}

std::string extract_oauth_code(std::string value) {
    value = trim_copy(value);
    std::size_t pos = value.find("code=");
    if (pos != std::string::npos) {
        std::size_t start = pos + 5;
        std::size_t end = value.find_first_of("&#", start);
        value = end == std::string::npos ? value.substr(start) : value.substr(start, end - start);
    }
    return compact_code(value);
}

int oauth_provider_index(const std::string& provider) {
    if (provider == "grok") return 4;
    if (provider == "gemini") return 3;
    if (provider == "glm") return 2;
    return provider == "anthropic" ? 1 : 0;
}

void cancel_oauth_code_login() {
    int index = g_ui.oauth_slot;
    g_ui.oauth_code_mode = false;
    g_ui.oauth_code_input_focused = false;
    g_ui.oauth_code_input.clear();
    {
        std::lock_guard<std::mutex> lock(g_app.mutex);
        auto& state = g_app.providers[index];
        ++state.operation_id;
        state.busy = false;
        state.status = "Login canceled";
    }
    set_target_height(wanted_panel_height());
    SDL_StopTextInput(g_ui.window);
}

void complete_oauth_code(std::string code, OAuthLoginSession session, unsigned long long operation_id) {
    int index = g_ui.oauth_slot;
    std::thread([code = std::move(code), session = std::move(session), operation_id, index] {
        try {
            OAuthCredentials credentials = oauth_finish_manual_login_provider(session, code);
            {
                std::lock_guard<std::mutex> lock(g_app.mutex);
                auto& state = g_app.providers[index];
                if (state.operation_id != operation_id) return;
                state.logged_in = true;
                state.account = provider_label(index);
                state.account_label = provider_label(index);
                state.status = "Login complete";
                state.busy = false;
                state.last_refresh_ms = 0;
            }
            refresh_usage_async_for(index, true);
        } catch (const std::exception& e) {
            std::lock_guard<std::mutex> lock(g_app.mutex);
            auto& state = g_app.providers[index];
            if (state.operation_id != operation_id || state.logged_in) return;
            state.status = e.what();
            state.busy = false;
            diagnostics_log(std::string(provider_key(index)) + " oauth verify error message=" + e.what());
        }
    }).detach();
}

void save_oauth_code() {
    std::string code = extract_oauth_code(g_ui.oauth_code_input);
    if (code.empty()) return;
    OAuthLoginSession session = g_ui.oauth_session;
    unsigned long long operation_id;
    int index = oauth_provider_index(session.provider);
    {
        std::lock_guard<std::mutex> lock(g_app.mutex);
        auto& state = g_app.providers[index];
        operation_id = state.operation_id;
        state.busy = true;
        state.status = std::string("Verifying ") + provider_label(index) + "...";
    }
    g_ui.oauth_code_mode = false;
    g_ui.oauth_code_input_focused = false;
    g_ui.oauth_code_input.clear();
    set_target_height(wanted_panel_height());
    SDL_StopTextInput(g_ui.window);
    complete_oauth_code(std::move(code), std::move(session), operation_id);
}

void begin_oauth_code_login(int index) {
    try {
        unsigned long long operation_id = 0;
        {
            std::lock_guard<std::mutex> lock(g_app.mutex);
            auto& state = g_app.providers[index];
            if (state.busy || state.logged_in) return;
            operation_id = ++state.operation_id;
            state.busy = true;
            state.status = std::string("Waiting for ") + provider_label(index) + " verification code...";
        }
        g_ui.oauth_slot = index;
        OAuthLoginSession session = oauth_begin_manual_login_provider(store_key(index));
        g_ui.oauth_session = session;
        g_ui.oauth_code_mode = true;
        g_ui.oauth_code_input_focused = true;
        g_ui.oauth_code_input.clear();
        set_target_height(wanted_panel_height());
        SDL_StartTextInput(g_ui.window);
        if (!g_ui.visible) show_panel();
        if (kind_of(index) == 4) {
            std::thread([session, operation_id] {
                try {
                    std::string code = wait_for_oauth_code_on(56121, "/callback", session.state, "Grok");
                    complete_oauth_code(std::move(code), session, operation_id);
                } catch (const std::exception&) {
                }
            }).detach();
        }
    } catch (const std::exception& e) {
        std::lock_guard<std::mutex> lock(g_app.mutex);
        g_app.providers[index].busy = false;
        g_app.providers[index].status = e.what();
        diagnostics_log(std::string(provider_key(index)) + " oauth browser error message=" + e.what());
    }
}

bool warm_async_for(int provider_index) {
    unsigned long long operation_id;
    {
        std::lock_guard<std::mutex> lock(g_app.mutex);
        auto& state = g_app.providers[provider_index];
        if (state.busy || !state.logged_in) return false;
        operation_id = ++state.operation_id;
        state.busy = true;
        state.status = "Warming " + std::string(provider_label(provider_index)) + "...";
        state.warm_state = 1;
        state.warm_error.clear();
    }

    std::thread([provider_index, operation_id] {
        try {
            warm_provider(store_key(provider_index));
            {
                std::lock_guard<std::mutex> lock(g_app.mutex);
                auto& state = g_app.providers[provider_index];
                if (state.operation_id != operation_id) return;
                state.status = "Warm request sent";
                state.warm_state = 2;
                state.warm_completed_ms = now_ms();
                state.last_refresh_ms = 0;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            {
                std::lock_guard<std::mutex> lock(g_app.mutex);
                auto& state = g_app.providers[provider_index];
                if (state.operation_id != operation_id) return;
                state.busy = false;
            }
            refresh_usage_async_for(provider_index, true);
        } catch (const std::exception& e) {
            std::lock_guard<std::mutex> lock(g_app.mutex);
            auto& state = g_app.providers[provider_index];
            if (state.operation_id != operation_id) return;
            state.status = e.what();
            state.busy = false;
            state.warm_state = 3;
            state.warm_error = e.what();
        }
    }).detach();
    return true;
}

void login_async_for(int provider_index) {
    int kind = kind_of(provider_index);
    if (kind == 3 || kind == 4) {
        begin_oauth_code_login(provider_index);
        return;
    }
    if (kind == 2 || kind == 5) {
        g_ui.api_key_slot = provider_index;
        if (g_ui.visible) anchor_current_bottom();
        g_ui.api_key_mode = true;
        g_ui.api_input_focused = true;
        g_ui.api_key_input.clear();
        set_target_height(wanted_panel_height());
        SDL_StartTextInput(g_ui.window);
        if (!g_ui.visible) show_panel();
        return;
    }

    unsigned long long operation_id;
    {
        std::lock_guard<std::mutex> lock(g_app.mutex);
        auto& state = g_app.providers[provider_index];
        if (state.busy) return;
        operation_id = ++state.operation_id;
        state.busy = true;
        state.status = "Waiting for " + std::string(provider_label(provider_index)) + " browser login...";
    }

    std::thread([provider_index, operation_id] {
        try {
            oauth_login_browser_provider(store_key(provider_index));
            {
                std::lock_guard<std::mutex> lock(g_app.mutex);
                auto& state = g_app.providers[provider_index];
                if (state.operation_id != operation_id) return;
                state.logged_in = true;
                state.status = "Login complete";
                state.busy = false;
            }
            refresh_usage_async_for(provider_index, true);
        } catch (const std::exception& e) {
            std::lock_guard<std::mutex> lock(g_app.mutex);
            auto& state = g_app.providers[provider_index];
            if (state.operation_id != operation_id) return;
            state.status = e.what();
            state.busy = false;
        }
    }).detach();
}

// Accepts a countdown ("20", "20m", "1h30", "in 2 hours") or a clock time ("3am", "3:15 pm", "15:30").
std::optional<long long> parse_warm_time(std::string input, long long now) {
    for (auto& c : input) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    input = trim_copy(input);
    for (const char* prefix : {"in ", "at "}) {
        if (input.rfind(prefix, 0) == 0) input = trim_copy(input.substr(3));
    }
    if (input.empty()) return std::nullopt;
    std::string compact;
    for (char c : input) if (!std::isspace(static_cast<unsigned char>(c))) compact += c;
    bool suffix = compact.size() > 2 && (compact.compare(compact.size() - 2, 2, "am") == 0 || compact.compare(compact.size() - 2, 2, "pm") == 0);
    if (suffix || compact.find(':') != std::string::npos) {
        bool pm = false, has_suffix = false;
        if (suffix) { pm = compact.back() == 'p'; has_suffix = true; compact.resize(compact.size() - 2); }
        size_t colon = compact.find(':');
        std::string hour_text = compact.substr(0, colon);
        std::string minute_text = colon == std::string::npos ? "0" : compact.substr(colon + 1);
        if (hour_text.empty() || minute_text.empty() || hour_text.size() > 2 || minute_text.size() > 2) return std::nullopt;
        for (char c : hour_text + minute_text) if (!std::isdigit(static_cast<unsigned char>(c))) return std::nullopt;
        int hour = std::stoi(hour_text), minute = std::stoi(minute_text);
        if (minute > 59) return std::nullopt;
        if (has_suffix) {
            if (hour < 1 || hour > 12) return std::nullopt;
            hour = hour % 12 + (pm ? 12 : 0);
        } else if (hour > 23) return std::nullopt;
        std::tm local = localtime_portable(static_cast<std::time_t>(now / 1000));
        local.tm_hour = hour; local.tm_min = minute; local.tm_sec = 0; local.tm_isdst = -1;
        long long target = static_cast<long long>(std::mktime(&local)) * 1000;
        if (target <= now) {
            local.tm_mday += 1; local.tm_isdst = -1;
            target = static_cast<long long>(std::mktime(&local)) * 1000;
        }
        return target;
    }
    long long seconds = 0;
    size_t i = 0;
    while (i < compact.size()) {
        if (!std::isdigit(static_cast<unsigned char>(compact[i]))) return std::nullopt;
        long long value = 0;
        while (i < compact.size() && std::isdigit(static_cast<unsigned char>(compact[i])) && value < 100000) value = value * 10 + (compact[i++] - '0');
        char unit = 0;
        if (i < compact.size()) {
            unit = compact[i];
            if (unit != 'h' && unit != 'm' && unit != 's') return std::nullopt;
            while (i < compact.size() && std::isalpha(static_cast<unsigned char>(compact[i]))) ++i;
        } else unit = 'm';
        seconds += value * (unit == 'h' ? 3600 : unit == 'm' ? 60 : 1);
    }
    if (seconds <= 0 || seconds > 7 * 24 * 3600) return std::nullopt;
    return now + seconds * 1000;
}

std::string format_warm_clock(long long at_ms) {
    std::time_t t = static_cast<std::time_t>(at_ms / 1000);
    std::tm local = localtime_portable(t);
    std::tm today = localtime_portable(static_cast<std::time_t>(now_ms() / 1000));
    std::ostringstream out;
    if (local.tm_yday != today.tm_yday || local.tm_year != today.tm_year) out << std::put_time(&local, "%a ");
    out << std::put_time(&local, "%I:%M %p");
    std::string s = out.str();
    size_t pos = s.find_first_of("0123456789");
    if (pos != std::string::npos && s[pos] == '0') s.erase(pos, 1);
    return s;
}

std::string warm_schedule_label(const ProviderState& state) {
    if (state.warm_at_ms > 0) {
        long long minutes = std::max(1LL, (state.warm_at_ms - now_ms() + 59999) / 60000);
        std::string in = minutes < 60 ? std::to_string(minutes) + " min" : std::to_string(minutes / 60) + "h " + std::to_string(minutes % 60) + "m";
        return "Warm at " + format_warm_clock(state.warm_at_ms) + " (in " + in + ")";
    }
    if (state.warm_auto) return "Auto-warm when session ends";
    return "";
}

bool warm_eligible(int index, const ProviderState& state) {
    int kind = kind_of(index);
    return state.primary_available && ((kind == 1 && state.primary_row == primary_row_label(index)) || state.primary_row == "5 hour") && ((kind >= 0 && kind <= 3) || kind == 5);
}

void set_warm_at(int index, long long at_ms) {
    std::lock_guard<std::mutex> lock(g_app.mutex);
    g_app.providers[index].warm_at_ms = at_ms;
}

void save_layout();

void open_schedule_input(SDL_Window* window, int index) {
    g_ui.schedule_input = true;
    g_ui.schedule_slot = index;
    g_ui.schedule_window = window;
    g_ui.schedule_error.clear();
    g_ui.schedule_text.clear();
    if (window) { SDL_RaiseWindow(window); SDL_StartTextInput(window); }
}

void close_schedule_input() {
    g_ui.schedule_input = false;
    g_ui.schedule_error.clear();
    g_ui.schedule_text.clear();
    if (g_ui.schedule_window) SDL_StopTextInput(g_ui.schedule_window);
    g_ui.schedule_window = nullptr;
}

void submit_schedule_input() {
    std::optional<long long> at = parse_warm_time(g_ui.schedule_text, now_ms());
    if (!at) {
        g_ui.schedule_error = "Try 20m, 1h30, 3am or 15:30";
        return;
    }
    set_warm_at(g_ui.schedule_slot, *at);
    close_schedule_input();
}

void open_warm_menu(SDL_Window* window, int index) {
    if (index < 0 || index >= kProviderCount) return;
    std::string pending;
    bool auto_on = false, logged_in = false;
    {
        std::lock_guard<std::mutex> lock(g_app.mutex);
        pending = g_app.providers[index].warm_at_ms > 0 ? warm_schedule_label(g_app.providers[index]) : "";
        auto_on = g_app.providers[index].warm_auto;
        logged_in = g_app.providers[index].logged_in;
    }
    if (!logged_in) return;
    int command = 5;
#if defined(_WIN32)
    HWND hwnd = window ? static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr)) : nullptr;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, 1, L"Warm now");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 2, L"Warm in 5 minutes");
    AppendMenuW(menu, MF_STRING, 3, L"Warm in 20 minutes");
    AppendMenuW(menu, MF_STRING, 4, L"Warm in 1 hour");
    AppendMenuW(menu, MF_STRING, 5, L"Schedule... (time or countdown)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 6, L"Warm when this session ends");
    AppendMenuW(menu, MF_STRING | (auto_on ? MF_CHECKED : 0), 7, L"Auto-warm every session");
    if (!pending.empty()) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        std::wstring label = L"Cancel: " + std::wstring(pending.begin(), pending.end());
        AppendMenuW(menu, MF_STRING, 8, label.c_str());
    }
    POINT pt{};
    GetCursorPos(&pt);
    if (hwnd) SetForegroundWindow(hwnd);
    command = static_cast<int>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr));
    if (hwnd) PostMessage(hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
#else
    (void)window; (void)pending; (void)auto_on;
#endif
    switch (command) {
    case 1: warm_async_for(index); break;
    case 2: set_warm_at(index, now_ms() + 5 * 60 * 1000); break;
    case 3: set_warm_at(index, now_ms() + 20 * 60 * 1000); break;
    case 4: set_warm_at(index, now_ms() + 60 * 60 * 1000); break;
    case 5: open_schedule_input(window, index); break;
    case 6: {
        long long reset = 0;
        { std::lock_guard<std::mutex> lock(g_app.mutex); reset = g_app.providers[index].primary_reset; }
        if (reset * 1000 > now_ms()) set_warm_at(index, reset * 1000 + 2000);
        else warm_async_for(index);
        break;
    }
    case 7: {
        {
            std::lock_guard<std::mutex> lock(g_app.mutex);
            auto& state = g_app.providers[index];
            state.warm_auto = !state.warm_auto;
            if (state.warm_auto) state.warm_auto_last_ms = 0;
        }
        save_layout();
        break;
    }
    case 8: set_warm_at(index, 0); break;
    default: break;
    }
}

void tick_warm_schedules() {
    static long long last = 0;
    long long now = now_ms();
    if (now - last < 1000) return;
    last = now;
    int slot = g_ui.schedule_slot;
    if (g_ui.schedule_input && (slot < 0 || (!g_ui.card_window_visible[slot] && !g_ui.meter_card_window_visible[slot]))) close_schedule_input();
    for (int i = 0; i < kProviderCount; ++i) {
        bool scheduled_due = false, auto_due = false;
        long long scheduled_at = 0;
        {
            std::lock_guard<std::mutex> lock(g_app.mutex);
            auto& state = g_app.providers[i];
            if (!state.logged_in || state.busy) continue;
            scheduled_at = state.warm_at_ms;
            scheduled_due = scheduled_at > 0 && now >= scheduled_at;
            auto_due = state.warm_auto && state.last_refresh_ms > 0 && warm_eligible(i, state) && (state.warm_auto_last_ms == 0 || now - state.warm_auto_last_ms >= 10 * 60 * 1000) &&
                       auto_warm_session_inactive(i, state.primary_used, state.primary_reset, now / 1000);
        }
        if (!(scheduled_due || auto_due) || !warm_async_for(i)) continue;
        std::lock_guard<std::mutex> lock(g_app.mutex);
        auto& state = g_app.providers[i];
        if (scheduled_due && state.warm_at_ms == scheduled_at) state.warm_at_ms = 0;
        if (auto_due && state.warm_auto) state.warm_auto_last_ms = now;
    }
}

void save_api_key() {
    std::string key = trim_copy(g_ui.api_key_input);
    if (key.empty()) return;
    int slot = g_ui.api_key_slot;
    bool opencode = kind_of(slot) == 5;
    save_api_key_provider(store_key(slot), key);
    {
        std::lock_guard<std::mutex> lock(g_app.mutex);
        auto& state = g_app.providers[slot];
        state.logged_in = true;
        state.account = opencode ? "OpenCode Go" : "GLM API key";
        state.account_label = opencode ? "Go" : "GLM";
        state.status = "API key saved";
        state.last_refresh_ms = 0;
    }
    g_ui.api_key_mode = false;
    g_ui.api_input_focused = false;
    set_target_height(wanted_panel_height());
    SDL_StopTextInput(g_ui.window);
    refresh_usage_async_for(slot, true);
}

void start_opencode_device_login() {
    int slot = g_ui.api_key_slot;
    if (kind_of(slot) != 5) return;
    unsigned long long operation_id;
    {
        std::lock_guard<std::mutex> lock(g_app.mutex);
        auto& state = g_app.providers[slot];
        if (state.busy) return;
        operation_id = ++state.operation_id;
        state.busy = true;
        state.status = "Waiting for OpenCode browser sign-in...";
    }
    g_ui.api_key_mode = false;
    g_ui.api_input_focused = false;
    g_ui.api_key_input.clear();
    set_target_height(wanted_panel_height());
    SDL_StopTextInput(g_ui.window);
    std::thread([slot, operation_id] {
        try {
            OpenCodeDeviceSession session = opencode_device_begin();
            open_browser(session.verify_url);
            OAuthCredentials credentials = opencode_device_wait(session);
            save_credentials_provider(store_key(slot), credentials);
            {
                std::lock_guard<std::mutex> lock(g_app.mutex);
                auto& state = g_app.providers[slot];
                if (state.operation_id != operation_id) return;
                state.logged_in = true;
                state.account = "OpenCode Go";
                state.account_label = "Go";
                state.status = "Login complete";
                state.busy = false;
                state.last_refresh_ms = 0;
            }
            refresh_usage_async_for(slot, true);
        } catch (const std::exception& e) {
            std::lock_guard<std::mutex> lock(g_app.mutex);
            auto& state = g_app.providers[slot];
            if (state.operation_id != operation_id) return;
            state.logged_in = provider_has_auth(slot);
            state.status = e.what();
            state.busy = false;
            diagnostics_log(std::string(provider_key(slot)) + " device login error message=" + e.what());
        }
    }).detach();
}

void set_color(Uint8 r, Uint8 g, Uint8 b, Uint8 a = 255) {
    SDL_SetRenderDrawColor(g_ui.renderer, r, g, b, a);
}

SDL_Color color(Uint8 r, Uint8 g, Uint8 b, Uint8 a = 255) {
    return SDL_Color{r, g, b, a};
}

bool inside_round_rect(float x, float y, float w, float h, float radius) {
    float cx = std::clamp(x, radius, w - radius);
    float cy = std::clamp(y, radius, h - radius);
    float dx = x - cx;
    float dy = y - cy;
    return dx * dx + dy * dy <= radius * radius;
}

float round_rect_sd(float x, float y, float w, float h, float radius) {
    float qx = std::abs(x - w * 0.5f) - (w * 0.5f - radius);
    float qy = std::abs(y - h * 0.5f) - (h * 0.5f - radius);
    float ox = std::max(qx, 0.0f);
    float oy = std::max(qy, 0.0f);
    return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - radius;
}

void aa_round_rect(Rect r, float radius, SDL_Color fill_color, SDL_Color = SDL_Color{0, 0, 0, 0}, float = 0, Uint8 alpha = 255) {
    constexpr int scale = 2;
    radius = std::min(radius, std::min(r.w, r.h) * 0.5f);
    int sw = std::max(1, static_cast<int>(std::ceil(r.w * scale)));
    int sh = std::max(1, static_cast<int>(std::ceil(r.h * scale)));
    SDL_Surface* surface = SDL_CreateSurface(sw, sh, SDL_PIXELFORMAT_RGBA32);
    if (!surface) return;
    SDL_ClearSurface(surface, 0, 0, 0, 0);
    auto* pixels = static_cast<Uint32*>(surface->pixels);
    int stride = surface->pitch / static_cast<int>(sizeof(Uint32));
    float a_scale = alpha / 255.0f * std::clamp(g_ui.draw_opacity, 0.0f, 1.0f);
    for (int py = 0; py < sh; ++py) {
        for (int px = 0; px < sw; ++px) {
            float x = (static_cast<float>(px) + 0.5f) / scale;
            float y = (static_cast<float>(py) + 0.5f) / scale;
            float coverage = std::clamp(0.5f - round_rect_sd(x, y, r.w, r.h, radius) * scale, 0.0f, 1.0f) * a_scale;
            if (coverage <= 0.001f) continue;
            Uint8 a = static_cast<Uint8>(coverage * 255.0f + 0.5f);
            pixels[py * stride + px] = SDL_MapSurfaceRGBA(surface,
                static_cast<Uint8>(fill_color.r * coverage + 0.5f),
                static_cast<Uint8>(fill_color.g * coverage + 0.5f),
                static_cast<Uint8>(fill_color.b * coverage + 0.5f), a);
        }
    }
    SDL_Texture* texture = SDL_CreateTextureFromSurface(g_ui.renderer, surface);
    if (texture) {
        SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
        SDL_SetTextureBlendMode(texture, g_ui.premul);
        SDL_FRect dst{r.x, r.y, r.w, r.h};
        SDL_RenderTexture(g_ui.renderer, texture, nullptr, &dst);
        SDL_DestroyTexture(texture);
    }
    SDL_DestroySurface(surface);
}

void fill(Rect r, Uint8 cr, Uint8 cg, Uint8 cb, Uint8 ca = 255) {
    SDL_FRect fr{r.x, r.y, r.w, r.h};
    set_color(cr, cg, cb, static_cast<Uint8>(ca * std::clamp(g_ui.draw_opacity, 0.0f, 1.0f)));
    SDL_RenderFillRect(g_ui.renderer, &fr);
}

void outline(Rect r, Uint8 cr, Uint8 cg, Uint8 cb) {
    SDL_FRect fr{r.x, r.y, r.w, r.h};
    set_color(cr, cg, cb, static_cast<Uint8>(255.0f * std::clamp(g_ui.draw_opacity, 0.0f, 1.0f)));
    SDL_RenderRect(g_ui.renderer, &fr);
}

void fill_round(Rect r, float radius, Uint8 cr, Uint8 cg, Uint8 cb, Uint8 ca = 255) {
    radius = std::min(radius, std::min(r.w, r.h) / 2.0f);
    set_color(cr, cg, cb, ca);
    fill({r.x + radius, r.y, r.w - radius * 2.0f, r.h}, cr, cg, cb, ca);
    fill({r.x, r.y + radius, r.w, r.h - radius * 2.0f}, cr, cg, cb, ca);
    int ri = static_cast<int>(std::ceil(radius));
    for (int y = 0; y < ri; ++y) {
        float dy = radius - static_cast<float>(y) - 0.5f;
        float dx = std::sqrt(std::max(0.0f, radius * radius - dy * dy));
        float left = radius - dx;
        float width = r.w - left * 2.0f;
        fill({r.x + left, r.y + static_cast<float>(y), width, 1.0f}, cr, cg, cb, ca);
        fill({r.x + left, r.y + r.h - static_cast<float>(y) - 1.0f, width, 1.0f}, cr, cg, cb, ca);
    }
}

void outline_round(Rect r, float radius, Uint8 cr, Uint8 cg, Uint8 cb) {
    for (int i = 0; i < 1; ++i) {
        outline({r.x + radius, r.y + i, r.w - radius * 2.0f, 1}, cr, cg, cb);
        outline({r.x + radius, r.y + r.h - 1 - i, r.w - radius * 2.0f, 1}, cr, cg, cb);
        outline({r.x + i, r.y + radius, 1, r.h - radius * 2.0f}, cr, cg, cb);
        outline({r.x + r.w - 1 - i, r.y + radius, 1, r.h - radius * 2.0f}, cr, cg, cb);
    }
    set_color(cr, cg, cb, 255);
    int ri = static_cast<int>(std::ceil(radius));
    for (int y = 0; y < ri; ++y) {
        float dy = radius - static_cast<float>(y) - 0.5f;
        float dx = std::sqrt(std::max(0.0f, radius * radius - dy * dy));
        SDL_RenderPoint(g_ui.renderer, r.x + radius - dx, r.y + y);
        SDL_RenderPoint(g_ui.renderer, r.x + r.w - radius + dx - 1, r.y + y);
        SDL_RenderPoint(g_ui.renderer, r.x + radius - dx, r.y + r.h - y - 1);
        SDL_RenderPoint(g_ui.renderer, r.x + r.w - radius + dx - 1, r.y + r.h - y - 1);
    }
}

TTF_Font* pick_font(bool bold, bool small = false) {
    if (small) {
        if (bold && g_ui.font_small_bold) return g_ui.font_small_bold;
        if (g_ui.font_small) return g_ui.font_small;
    }
    return bold && g_ui.font_bold ? g_ui.font_bold : g_ui.font;
}

std::pair<int, int> measure_text(const std::string& s, bool bold = false, bool small = false) {
    int w = 0;
    int h = 0;
    TTF_Font* font = pick_font(bold, small);
    if (!font || s.empty()) return {0, 0};
    TTF_GetStringSize(font, s.c_str(), s.size(), &w, &h);
    float scale = std::max(1.0f, g_ui.render_scale);
    return {
        static_cast<int>(std::ceil(static_cast<float>(w) / scale)),
        static_cast<int>(std::ceil(static_cast<float>(h) / scale))
    };
}

void text(float x, float y, const std::string& s, Uint8 r = 245, Uint8 g = 245, Uint8 b = 247, bool bold = false, bool small = false) {
    if (s.empty()) return;
    TTF_Font* font = pick_font(bold, small);
    if (!font) return;
    SDL_Surface* surface = TTF_RenderText_Blended(font, s.c_str(), s.size(), color(r, g, b, static_cast<Uint8>(255.0f * std::clamp(g_ui.draw_opacity, 0.0f, 1.0f))));
    if (!surface) return;
    SDL_Texture* texture = SDL_CreateTextureFromSurface(g_ui.renderer, surface);
    if (texture) {
        float scale = std::max(1.0f, g_ui.render_scale);
        SDL_FRect dst{x, y, static_cast<float>(surface->w) / scale, static_cast<float>(surface->h) / scale};
        SDL_RenderTexture(g_ui.renderer, texture, nullptr, &dst);
        SDL_DestroyTexture(texture);
    }
    SDL_DestroySurface(surface);
}

std::string clip_text(const std::string& s, int max_width, bool bold = false, bool small = false) {
    if (measure_text(s, bold, small).first <= max_width) return s;
    std::string out = s;
    while (!out.empty() && measure_text(out + "...", bold, small).first > max_width) out.pop_back();
    return out.empty() ? "..." : out + "...";
}

std::string masked_input_text(const std::string& value, int max_width) {
    std::string masked(value.size(), '*');
    while (!masked.empty() && measure_text(masked).first > max_width) masked.erase(masked.begin());
    return masked;
}

void button_styled(Rect r, const std::string& label, bool enabled, SDL_Color text_color, bool small = true) {
    aa_round_rect(r, 8,
        color(enabled ? 36 : 28, enabled ? 36 : 28, enabled ? 38 : 30),
        color(enabled ? 58 : 42, enabled ? 58 : 42, enabled ? 62 : 46));
    if (!enabled) text_color = color(120, 120, 122);
    auto [tw, th] = measure_text(label, false, small);
    float tx = r.x + std::max(6.0f, (r.w - static_cast<float>(tw)) / 2.0f);
    float ty = r.y + std::max(2.0f, (r.h - static_cast<float>(th)) / 2.0f);
    text(tx, ty, label, text_color.r, text_color.g, text_color.b, false, small);
}

void button(Rect r, const std::string& label, bool enabled = true) {
    button_styled(r, label, enabled, color(245, 245, 247));
}

void cycle_button(Rect r, const std::string& label, Rect* previous, Rect* next) {
    button(r, label, true);
    *previous = {r.x, r.y, 24, r.h};
    *next = {r.x + r.w - 24, r.y, 24, r.h};
    text(previous->x + 8, r.y + 5, "<", 174, 174, 178, true, true);
    text(next->x + 8, r.y + 5, ">", 174, 174, 178, true, true);
}

void usage_track(float x, float y, float width, double used, bool weekly) {
    fill_round({x, y, width, 6}, 3, 44, 44, 48);
    float fw = static_cast<float>(display_percent(used) / 100.0 * width);
    if (fw <= 0.5f) return;
    float fill_width = std::max(6.0f, fw);
    Uint8 br = weekly ? 48 : 240;
    Uint8 bg = weekly ? 209 : 196;
    Uint8 bb = weekly ? 88 : 64;
    fill_round({x, y, fill_width, 6}, 3, br, bg, bb);
    if (!g_ui.animations_enabled || fill_width < 12.0f) return;
    float speed = weekly ? 48.0f : 92.0f;
    float sheen_width = weekly ? std::min(28.0f, std::max(12.0f, fill_width * 0.22f)) : std::min(24.0f, std::max(10.0f, fill_width * 0.14f));
    float phase = std::fmod(g_ui.ring_time * speed + y * 1.7f, fill_width + sheen_width) - sheen_width;
    float sheen_center = x + phase + sheen_width * 0.5f;
    auto band = [&](float width, Uint8 alpha) {
        float left = std::max(x, sheen_center - width * 0.5f);
        float right = std::min(x + fill_width, sheen_center + width * 0.5f);
        if (right <= left) return;
        float pulse = 0.5f + 0.5f * std::sin(g_ui.ring_time * (weekly ? 1.8f : 3.6f) + y * 0.03f);
        Uint8 hr = weekly ? static_cast<Uint8>(72.0f + 60.0f * pulse) : static_cast<Uint8>(236.0f + 19.0f * pulse);
        Uint8 hg = weekly ? static_cast<Uint8>(218.0f + 37.0f * pulse) : static_cast<Uint8>(150.0f + 70.0f * pulse);
        Uint8 hb = weekly ? static_cast<Uint8>(150.0f + 65.0f * pulse) : static_cast<Uint8>(218.0f + 37.0f * pulse);
        for (float sx = left; sx < right; sx += 0.5f) {
            float distance = std::abs((sx + 0.25f - sheen_center) / (width * 0.5f));
            float strength = std::max(0.0f, 1.0f - distance * distance);
            float edge = std::min(sx + 0.25f - x, x + fill_width - sx - 0.25f);
            float inset = edge < 3.0f ? 3.0f - std::sqrt(std::max(0.0f, 9.0f - (3.0f - edge) * (3.0f - edge))) : 0.0f;
            fill({sx, y + inset, std::min(0.5f, right - sx), 6.0f - inset * 2.0f}, hr, hg, hb, static_cast<Uint8>(alpha * strength));
        }
    };
    if (weekly) {
        float pulse = 0.5f + 0.5f * std::sin(g_ui.ring_time * 1.8f + y * 0.02f);
        band(sheen_width, static_cast<Uint8>(62.0f + 20.0f * pulse));
        band(sheen_width * 0.58f, static_cast<Uint8>(116.0f + 28.0f * pulse));
        band(sheen_width * 0.24f, static_cast<Uint8>(208.0f + 24.0f * pulse));
    } else {
        band(sheen_width, 72);
        band(sheen_width * 0.58f, 136);
        band(sheen_width * 0.24f, 224);
        float spark_phase = std::fmod(g_ui.ring_time * 145.0f + y * 2.3f, fill_width + 10.0f) - 10.0f;
        auto spark = [&](float offset, float size, Uint8 alpha) {
            float center = x + spark_phase + offset;
            float left = std::max(x, center - size * 0.5f);
            float right = std::min(x + fill_width, center + size * 0.5f);
            if (right > left) fill_round({left, y + 1, right - left, 4}, 2, 232, 218, 255, alpha);
        };
        spark(0, 3.0f, 228);
        spark(-6, 2.0f, 146);
        spark(7, 1.6f, 112);
    }
}

SDL_FPoint rotate_point(float x, float y, float cx, float cy, float radians) {
    float s = std::sin(radians);
    float c = std::cos(radians);
    x -= cx;
    y -= cy;
    return {cx + x * c - y * s, cy + x * s + y * c};
}

void thick_line(SDL_FPoint a, SDL_FPoint b, float width, SDL_Color c) {
    float dx = b.x - a.x;
    float dy = b.y - a.y;
    float len = std::sqrt(dx * dx + dy * dy);
    if (len <= 0.0f) return;
    float ox = -dy / len * width * 0.5f;
    float oy = dx / len * width * 0.5f;
    SDL_FColor fc{c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f * std::clamp(g_ui.draw_opacity, 0.0f, 1.0f)};
    SDL_Vertex verts[4] = {
        {{a.x + ox, a.y + oy}, fc, {0, 0}},
        {{a.x - ox, a.y - oy}, fc, {0, 0}},
        {{b.x - ox, b.y - oy}, fc, {0, 0}},
        {{b.x + ox, b.y + oy}, fc, {0, 0}},
    };
    int indices[6] = {0, 1, 2, 0, 2, 3};
    SDL_RenderGeometry(g_ui.renderer, nullptr, verts, 4, indices, 6);
}

void filled_quad(SDL_FPoint a, SDL_FPoint b, SDL_FPoint c, SDL_FPoint d, SDL_Color col) {
    SDL_FColor fc{col.r / 255.0f, col.g / 255.0f, col.b / 255.0f, col.a / 255.0f * std::clamp(g_ui.draw_opacity, 0.0f, 1.0f)};
    SDL_Vertex verts[4] = {
        {a, fc, {0, 0}},
        {b, fc, {0, 0}},
        {c, fc, {0, 0}},
        {d, fc, {0, 0}},
    };
    int indices[6] = {0, 1, 2, 0, 2, 3};
    SDL_RenderGeometry(g_ui.renderer, nullptr, verts, 4, indices, 6);
}

void filled_polygon(const std::vector<SDL_FPoint>& points, SDL_Color col) {
    if (points.size() < 3) return;
    SDL_FColor fc{col.r / 255.0f, col.g / 255.0f, col.b / 255.0f, col.a / 255.0f * std::clamp(g_ui.draw_opacity, 0.0f, 1.0f)};
    std::vector<SDL_Vertex> verts;
    std::vector<int> indices;
    verts.reserve(points.size());
    for (const auto& point : points) {
        verts.push_back({point, fc, {0, 0}});
    }
    for (int i = 1; i + 1 < static_cast<int>(points.size()); ++i) {
        indices.push_back(0);
        indices.push_back(i);
        indices.push_back(i + 1);
    }
    SDL_RenderGeometry(g_ui.renderer, nullptr, verts.data(), static_cast<int>(verts.size()),
        indices.data(), static_cast<int>(indices.size()));
}

void stroke_arc(float cx, float cy, float radius, float thickness, float t0, float t1, SDL_Color c) {
    if (t1 <= t0) return;
    int steps = std::max(8, static_cast<int>(std::ceil(std::abs(t1 - t0) * radius * 1.6f)));
    SDL_FPoint prev{};
    for (int i = 0; i <= steps; ++i) {
        float t = t0 + (t1 - t0) * (static_cast<float>(i) / static_cast<float>(steps));
        SDL_FPoint p{cx + std::sin(t) * radius, cy - std::cos(t) * radius};
        if (i) thick_line(prev, p, thickness, c);
        prev = p;
    }
}

void draw_ring(float cx, float cy, float radius, double used, SDL_Color accent, float opacity = 1.0f, SDL_Color track = color(52, 52, 56), float thickness = 4.5f, float phase = 0.0f, float pulse = 1.0f) {
    const int scale = 3;
    int size = static_cast<int>(std::ceil((radius + thickness + 2.0f) * 2.0f * scale));
    SDL_Surface* surface = SDL_CreateSurface(size, size, SDL_PIXELFORMAT_RGBA32);
    if (!surface) return;
    SDL_ClearSurface(surface, 0, 0, 0, 0);
    auto* pixels = static_cast<Uint32*>(surface->pixels);
    int stride = surface->pitch / static_cast<int>(sizeof(Uint32));
    float ocx = static_cast<float>(size) * 0.5f;
    float orad = radius * scale;
    float othick = thickness * scale;
    float sweep = static_cast<float>(std::clamp(used, 0.0, 100.0) / 100.0 * 6.2831853f);
    for (int py = 0; py < size; ++py) {
        for (int px = 0; px < size; ++px) {
            float dx = static_cast<float>(px) + 0.5f - ocx;
            float dy = static_cast<float>(py) + 0.5f - ocx;
            float d = std::sqrt(dx * dx + dy * dy);
            float cover = std::clamp(othick * 0.5f + 0.85f - std::abs(d - orad), 0.0f, 1.0f);
            if (cover <= 0.001f) continue;
            float ang = std::atan2(dx, -dy);
            if (ang < 0) ang += 6.2831853f;
            bool on_progress = sweep > 0.02f && ang <= sweep;
            SDL_Color c = on_progress ? accent : track;
            if (on_progress && g_ui.animations_enabled) {
                float delta = std::abs(std::atan2(std::sin(ang - phase), std::cos(ang - phase)));
                float sheen = std::clamp(1.0f - delta / 0.68f, 0.0f, 1.0f) * 0.72f;
                float luminance = 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
                SDL_Color sheen_color = luminance > 150.0f ? color(28, 28, 34) : color(255, 255, 255);
                c.r = static_cast<Uint8>(c.r + (sheen_color.r - c.r) * sheen);
                c.g = static_cast<Uint8>(c.g + (sheen_color.g - c.g) * sheen);
                c.b = static_cast<Uint8>(c.b + (sheen_color.b - c.b) * sheen);
            }
            float a = cover * std::clamp(opacity * pulse, 0.0f, 1.0f);
            pixels[py * stride + px] = SDL_MapSurfaceRGBA(surface,
                static_cast<Uint8>(c.r * a + 0.5f),
                static_cast<Uint8>(c.g * a + 0.5f),
                static_cast<Uint8>(c.b * a + 0.5f),
                static_cast<Uint8>(a * 255.0f + 0.5f));
        }
    }
    SDL_Texture* texture = SDL_CreateTextureFromSurface(g_ui.renderer, surface);
    SDL_DestroySurface(surface);
    if (!texture) return;
    SDL_SetTextureBlendMode(texture, g_ui.premul);
    SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
    float draw = static_cast<float>(size) / static_cast<float>(scale);
    SDL_FRect dst{cx - draw * 0.5f, cy - draw * 0.5f, draw, draw};
    SDL_RenderTexture(g_ui.renderer, texture, nullptr, &dst);
    SDL_DestroyTexture(texture);
}

void draw_provider_glyph(float cx, float cy, int index, SDL_Color, Uint8 alpha = 255) {
    int kind = kind_of(index);
    SDL_Texture* texture = icon_provider(kind < 0 ? 0 : kind);
    if (texture) SDL_SetTextureAlphaMod(texture, static_cast<Uint8>(alpha * std::clamp(g_ui.draw_opacity, 0.0f, 1.0f)));
    icons_draw(texture, cx, cy, 18.0f);
    if (texture) SDL_SetTextureAlphaMod(texture, 255);
}

void draw_gear_icon(Rect r, float = 0) {
    icons_draw(icon_gear(), r.x + r.w * 0.5f, r.y + r.h * 0.5f, 18.0f);
}

void draw_pin_icon(Rect r, bool on, float = 0) {
    SDL_Texture* texture = icon_pin();
    if (on) fill_round({r.x + 4, r.y + 4, r.w - 8, r.h - 8}, 8, 48, 209, 88);
    if (texture) SDL_SetTextureColorMod(texture, on ? 255 : 174, on ? 255 : 174, on ? 255 : 178);
    if (texture) SDL_SetTextureAlphaMod(texture, static_cast<Uint8>(255.0f * std::clamp(g_ui.draw_opacity, 0.0f, 1.0f)));
    icons_draw(texture, r.x + r.w * 0.5f, r.y + r.h * 0.5f, 18.0f);
    if (texture) {
        SDL_SetTextureColorMod(texture, 255, 255, 255);
        SDL_SetTextureAlphaMod(texture, 255);
    }
}

void draw_star_icon(Rect r, bool on) {
    SDL_Texture* texture = icon_star();
    if (!texture) return;
    SDL_SetTextureColorMod(texture, on ? 255 : 108, on ? 204 : 108, on ? 72 : 116);
    SDL_SetTextureAlphaMod(texture, static_cast<Uint8>(255.0f * std::clamp(g_ui.draw_opacity, 0.0f, 1.0f)));
    icons_draw(texture, r.x + r.w * 0.5f, r.y + r.h * 0.5f, 18.0f);
    SDL_SetTextureColorMod(texture, 255, 255, 255);
    SDL_SetTextureAlphaMod(texture, 255);
}

void draw_status_dot(float x, float y, bool on) {
    fill_round({x, y, 7, 7}, 3.5f, on ? 48 : 72, on ? 209 : 72, on ? 88 : 76);
}

void draw_left_card_chrome(float x, float y, float h, Uint8 alpha, bool tail = true, std::optional<bool> tail_right_override = std::nullopt) {
    g_ui.callout_rect = {x, y, static_cast<float>(kCalloutWidth), h};
    aa_round_rect(g_ui.callout_rect, static_cast<float>(kCardRadius), color(18, 18, 20), color(18, 18, 20), 0, alpha);
    if (!tail) return;
    float cy = y + h * 0.5f;
    SDL_Color tcol = color(18, 18, 20);
    tcol.a = alpha;
    float dock_cx = g_ui.dock_ox + static_cast<float>(kDockWidth) * 0.5f;
    bool tail_right = tail_right_override.value_or(dock_cx >= x + static_cast<float>(kCalloutWidth) * 0.5f);
    if (tail_right) {
        filled_polygon({
            {x + static_cast<float>(kCalloutWidth) - 2.0f, cy - 8.0f},
            {x + static_cast<float>(kCalloutWidth) - 2.0f, cy + 8.0f},
            {x + static_cast<float>(kCalloutWidth + kTailWidth), cy}
        }, tcol);
    } else {
        filled_polygon({
            {x + 2.0f, cy - 8.0f},
            {x + 2.0f, cy + 8.0f},
            {x - static_cast<float>(kTailWidth), cy}
        }, tcol);
    }
}

void draw_input_field(Rect box, const std::string& masked, bool focused) {
    aa_round_rect(box, 8, color(28, 28, 32), focused ? color(80, 80, 86) : color(52, 52, 56));
    text(box.x + 10, box.y + 8, masked, 245, 245, 247, false, true);
    if (focused && ((SDL_GetTicks() / 500) % 2 == 0)) {
        auto [tw, th] = measure_text(masked, false, true);
        fill({box.x + 10 + static_cast<float>(tw) + 2.0f, box.y + 7, 1.5f, 16}, 245, 245, 247);
    }
}

void draw_model_card_content(int index, float card_x, float card_y, const ProviderState& state, int selected, Uint8 alpha, bool tail, std::optional<bool> tail_right = std::nullopt) {
    float card_h = static_cast<float>(callout_height_for(state));
    draw_left_card_chrome(card_x, card_y, card_h, alpha, tail, tail_right);
    g_ui.model_callout_rect[index] = g_ui.callout_rect;
    g_ui.model_warm_button[index] = {};
    g_ui.card_warm_button[index] = {};
    bool scheduling = g_ui.schedule_input && g_ui.schedule_slot == index;
    if (warm_eligible(index, state) && !scheduling) {
        Rect flame{card_x + static_cast<float>(kCalloutWidth) - 90, card_y + 10, 28, 28};
        g_ui.model_warm_button[index] = flame;
        g_ui.card_warm_button[index] = flame;
        SDL_Color flame_color = state.warm_state == 3 ? color(255, 96, 96) : (state.warm_state == 2 ? color(88, 220, 130) : (state.busy ? color(255, 196, 96) : (state.logged_in ? color(255, 156, 64) : color(86, 86, 92))));
        float fx = flame.x + 14, fy = flame.y + 14;
        SDL_Texture* flame_texture = icon_flame();
        if (flame_texture) {
            SDL_SetTextureColorMod(flame_texture, flame_color.r, flame_color.g, flame_color.b);
            icons_draw(flame_texture, fx, fy, 21.0f);
            SDL_SetTextureColorMod(flame_texture, 255, 255, 255);
        }
    }
    draw_provider_glyph(card_x + 28, card_y + 26, index, provider_accent(index));
    std::string title = provider_label(index);
    if (acct_of(index) > 0) title += " " + std::to_string(acct_of(index) + 1);
    text(card_x + 44, card_y + 16, title, 245, 245, 247, true);
    g_ui.model_pin_button[index] = {card_x + static_cast<float>(kCalloutWidth) - 58, card_y + 10, 28, 28};
    if (index == selected) g_ui.callout_pin_button = g_ui.model_pin_button[index];
    draw_pin_icon(g_ui.model_pin_button[index], g_ui.model_pinned[index], g_ui.model_pinned[index] ? 1.0f : 0.0f);
    auto row = [&](float y, const std::string& label, bool available, double used, long long reset, bool weekly) {
        if (!available) return;
        text(card_x + 18, y, label, 245, 245, 247, false, true);
        bool inactive = !weekly && session_inactive(index, used, reset);
        std::string reset_text = inactive ? "" : format_reset_phrase(reset);
        auto [rw, rh] = measure_text(reset_text, false, true);
        text(card_x + static_cast<float>(kCalloutWidth) - 18 - rw, y, reset_text, 142, 142, 147, false, true);
        usage_track(card_x + 18, y + 20, static_cast<float>(kCalloutWidth) - 36, inactive ? (g_ui.show_remaining ? 100.0 : 0.0) : used, weekly);
        text(card_x + 18, y + 30, inactive ? "--" : std::to_string(static_cast<int>(std::round(display_percent(used)))) + (g_ui.show_remaining ? "% Left" : "% Used"), 174, 174, 178, false, true);
    };
    if (scheduling) {
        if (!g_ui.schedule_error.empty()) text(card_x + 18, card_y + 38, g_ui.schedule_error, 255, 96, 96, false, true);
        else text(card_x + 18, card_y + 38, "A time (3am, 15:30) or countdown (20m, 1h30)", 142, 142, 147, false, true);
        g_ui.schedule_box = {card_x + 18, card_y + 52, static_cast<float>(kCalloutWidth) - 36, 26};
        draw_input_field(g_ui.schedule_box, clip_text(g_ui.schedule_text, kCalloutWidth - 56, false, true), true);
        g_ui.schedule_ok = {card_x + 18, card_y + 82, 144, 24};
        g_ui.schedule_cancel = {card_x + static_cast<float>(kCalloutWidth) - 162, card_y + 82, 144, 24};
        button(g_ui.schedule_ok, "Schedule", !g_ui.schedule_text.empty());
        button(g_ui.schedule_cancel, "Cancel", true);
        return;
    }
    if (state.warm_state != 0) {
        std::string warm_label = state.warm_state == 1 ? "Warming..." : (state.warm_state == 2 ? "Warm request sent" : "Retry: " + state.warm_error);
        float previous_opacity = g_ui.draw_opacity;
        if (state.warm_state == 2) g_ui.draw_opacity *= std::clamp((2400.0f - static_cast<float>(now_ms() - state.warm_completed_ms)) / 900.0f, 0.0f, 1.0f);
        text(card_x + 18, card_y + 36, clip_text(warm_label, 290, false, true), state.warm_state == 3 ? 255 : 142, state.warm_state == 3 ? 96 : 142, state.warm_state == 3 ? 96 : 147, false, true);
        g_ui.draw_opacity = previous_opacity;
    } else {
        std::string scheduled = warm_schedule_label(state);
        if (!scheduled.empty()) text(card_x + 18, card_y + 36, clip_text(scheduled, 290, false, true), 255, 176, 96, false, true);
    }
    float y = card_y + 48;
    if (state.primary_available) { row(y, state.primary_row, true, state.primary_used, state.primary_reset, false); y += 56; }
    if (state.secondary_available) { row(y, state.secondary_row, true, state.secondary_used, state.secondary_reset, true); y += 56; }
    if (state.tertiary_shown) row(y, state.tertiary_row, true, state.tertiary_used, state.tertiary_reset, true);
}

void draw_panel() {
    icons_set_renderer(g_ui.renderer);
    g_ui.draw_opacity = 1.0f;
    set_color(0, 0, 0, 0);
    SDL_RenderClear(g_ui.renderer);
    int selected = 0;
    bool enabled[kProviderCount]{};
    ProviderState states[kProviderCount]{};
    {
        std::lock_guard<std::mutex> lock(g_app.mutex);
        selected = g_app.selected;
        for (int i = 0; i < kProviderCount; ++i) {
            enabled[i] = g_app.enabled[i];
            states[i] = g_app.providers[i];
        }
    }
    int visible = 0;
    int visible_index[kProviderCount];
    visible = collect_visible(visible_index);
    if (visible == 0 && !g_ui.meter_pinned[selected]) {
        visible_index[0] = selected;
        visible = 1;
    }
    float dx = dock_x();
    float dy = g_ui.dock_oy;
    float dock_h = static_cast<float>(dock_height());
    g_ui.dock_rect = {dx, dy, static_cast<float>(kDockWidth), dock_h};
    g_ui.callout_pin_button = {};
    g_ui.settings_fill_toggle = {};
    g_ui.settings_models_tab = {};
    g_ui.settings_preferences_tab = {};
    g_ui.settings_refresh_interval = {};
    g_ui.settings_scale = {};
    g_ui.settings_time_format = {};
    g_ui.settings_window_mode = {};
    g_ui.settings_refresh_prev = {};
    g_ui.settings_refresh_next = {};
    g_ui.settings_scale_prev = {};
    g_ui.settings_scale_next = {};
    g_ui.settings_time_prev = {};
    g_ui.settings_time_next = {};
    g_ui.settings_window_prev = {};
    g_ui.settings_window_next = {};
    g_ui.settings_update_toggle = {};
    g_ui.settings_check_updates = {};
    g_ui.settings_animation_toggle = {};
    g_ui.settings_tray_icon_mode = {};
    g_ui.update_yes = {};
    g_ui.update_later = {};
    g_ui.update_ignore = {};
    for (int i = 0; i < kProviderCount; ++i) {
        g_ui.model_callout_rect[i] = {};
        g_ui.model_pin_button[i] = {};
        g_ui.model_warm_button[i] = {};
        g_ui.settings_star[i] = {};
    }
    aa_round_rect(g_ui.dock_rect, static_cast<float>(kDockRadius), color(18, 18, 20));
    for (int slot = 0; slot < kProviderCount; ++slot) g_ui.ring_slots[slot] = {};
    float slot_y = static_cast<float>(kDockPad);
    for (int n = 0; n < visible; ++n) {
        int i = visible_index[n];
        float slot_weight = g_ui.meter_pinned[i] ? g_ui.dock_drop_anim[i] : g_ui.slot_anim[i];
        float base_cy = dy + slot_y + kRingSize * 0.5f;
        slot_y += kRingSlot * std::clamp(slot_weight, 0.0f, 1.0f);
        float pickup = std::clamp(g_ui.reorder_anim[i], 0.0f, 1.0f);
        float cy = base_cy - 8.0f * pickup;
        float cx = dx + kDockWidth * 0.5f;
        g_ui.ring_slots[i] = {dx + 6, base_cy - 30, static_cast<float>(kDockWidth) - 12, 68};
        float pop = 1.0f + 0.08f * g_ui.hover_anim[i] + 0.12f * pickup;
        SDL_Color accent = provider_accent(i);
        if (g_ui.hover_anim[i] > 0.01f) {
            accent.r = static_cast<Uint8>(std::min(255.0f, accent.r + 28 * g_ui.hover_anim[i]));
            accent.g = static_cast<Uint8>(std::min(255.0f, accent.g + 28 * g_ui.hover_anim[i]));
            accent.b = static_cast<Uint8>(std::min(255.0f, accent.b + 28 * g_ui.hover_anim[i]));
        }
        bool inactive = session_inactive(i, states[i].primary_used, states[i].primary_reset);
        double used = inactive ? 0.0 : display_percent(g_ui.used_anim[i]);
        float materialize = std::clamp(g_ui.slot_anim[i], 0.0f, 1.0f);
        float pulse = 1.0f;
        float phase = g_ui.animations_enabled ? std::fmod(g_ui.ring_time * 1.8f + static_cast<float>(i) * 1.7f, 6.2831853f) : 0.0f;
        float thickness = 4.75f;
        draw_ring(cx, cy, 23.0f * pop * (0.68f + 0.32f * materialize), used, accent, materialize, color(52, 52, 56), thickness, phase, pulse);
        draw_provider_glyph(cx, cy, i, accent, static_cast<Uint8>(materialize * 255.0f));
        std::string pct = states[i].logged_in && !inactive ? (std::to_string(static_cast<int>(std::round(used))) + "%") : "--";
        auto [tw, th] = measure_text(pct, false, true);
        text(cx - tw * 0.5f, cy + 26.0f, pct, static_cast<Uint8>(245.0f * materialize), static_cast<Uint8>(245.0f * materialize), static_cast<Uint8>(247.0f * materialize), false, true);
    }
    float footer_y = dy + dock_h - kDockFooter + 2.0f;
    g_ui.gear_button = {dx + 8, footer_y, 36, 36};
    g_ui.pin_button = {dx + 48, footer_y, 36, 36};
    draw_gear_icon(g_ui.gear_button, g_ui.gear_hot);
    draw_pin_icon(g_ui.pin_button, g_ui.pinned, g_ui.pin_hot);
    fill_round({dx + kDockWidth * 0.5f - 7.0f, dy + dock_h - 7.0f, 14, 3}, 1.5f, 100, 100, 106, 190);
    bool left_open = left_sheet_open();
    if (left_open && g_ui.settings_anim > 0.02f) {
        Uint8 alpha = static_cast<Uint8>(std::clamp(g_ui.settings_anim, 0.0f, 1.0f) * 255.0f);
        g_ui.draw_opacity = alpha / 255.0f;
        if (left_sheet_open()) {
            float card_x = snap_callout_x();
            float card_y = 0, card_h = 0;
            left_card_geom(&card_y, &card_h);
            draw_left_card_chrome(card_x, card_y, card_h, 255);
            if (g_ui.update_dialog_open) {
                if (g_ui.update_installing) {
                    text(card_x + 18, card_y + 16, "Updating", 245, 245, 247, true);
                    text(card_x + 18, card_y + 48, "Downloading version " + g_ui.update_version + "...", 245, 245, 247, false, true);
                    text(card_x + 18, card_y + 72, "The app will restart automatically.", 142, 142, 147, false, true);
                    double progress = std::clamp(g_ui.update_progress, 0.0, 1.0);
                    double track_used = g_ui.show_remaining ? 100.0 - progress * 100.0 : progress * 100.0;
                    usage_track(card_x + 18, card_y + 96, static_cast<float>(kCalloutWidth) - 36.0f, track_used, false);
                    text(card_x + 18, card_y + 108, std::to_string(static_cast<int>(std::round(progress * 100.0))) + "% downloaded", 174, 174, 178, false, true);
                    g_ui.update_yes = {};
                    g_ui.update_later = {};
                    g_ui.update_ignore = {};
                } else if (!g_ui.update_error.empty()) {
                    text(card_x + 18, card_y + 16, "Update failed", 245, 245, 247, true);
                    text(card_x + 18, card_y + 48, clip_text(g_ui.update_error, 300, false, true), 240, 120, 120, false, true);
                    text(card_x + 18, card_y + 76, "Try again or choose Later.", 142, 142, 147, false, true);
                    g_ui.update_ignore = {};
                    g_ui.update_yes = {card_x + 18, card_y + 150, 144, 30};
                    g_ui.update_later = {card_x + 174, card_y + 150, 144, 30};
                    button_styled(g_ui.update_yes, "Retry", true, color(245, 245, 247), true);
                    button(g_ui.update_later, "Later", true);
                } else {
                    text(card_x + 18, card_y + 16, "Update available", 245, 245, 247, true);
                    text(card_x + 18, card_y + 46, "Version " + g_ui.update_version + " is ready.", 245, 245, 247, false, true);
                    text(card_x + 18, card_y + 68, "Download and restart automatically?", 142, 142, 147, false, true);
                    g_ui.update_ignore = {card_x + 18, card_y + 100, 18, 18};
                    aa_round_rect(g_ui.update_ignore, 4, color(36, 36, 38), color(72, 72, 78));
                    if (g_ui.update_ignore_checked) fill_round({g_ui.update_ignore.x + 4, g_ui.update_ignore.y + 4, 10, 10}, 5, 48, 209, 88);
                    text(card_x + 46, card_y + 99, "Ignore this update", 174, 174, 178, false, true);
                    g_ui.update_yes = {card_x + 18, card_y + 150, 144, 30};
                    g_ui.update_later = {card_x + 174, card_y + 150, 144, 30};
                    button_styled(g_ui.update_yes, "Yes", true, color(245, 245, 247), true);
                    button(g_ui.update_later, "Later", true);
                }
            } else if (g_ui.api_key_mode) {
                bool opencode = kind_of(g_ui.api_key_slot) == 5;
                text(card_x + 18, card_y + 16, opencode ? "OpenCode Go" : "GLM API key", 245, 245, 247, true);
                text(card_x + 18, card_y + 40, opencode ? "Paste an API key or sign in with your account." : "Paste key. Saved in the platform secret store.", 142, 142, 147, false, true);
                g_ui.api_input = {card_x + 18, card_y + 68, 300, 32};
                draw_input_field(g_ui.api_input, masked_input_text(g_ui.api_key_input, 280), g_ui.api_input_focused);
                g_ui.api_ok = {card_x + 18, card_y + 112, opencode ? 92.0f : 144.0f, 30};
                g_ui.api_browser = opencode ? Rect{card_x + 116, card_y + 112, 100, 30} : Rect{};
                g_ui.api_cancel = {card_x + (opencode ? 222.0f : 174.0f), card_y + 112, opencode ? 96.0f : 144.0f, 30};
                button(g_ui.api_ok, "Save", !g_ui.api_key_input.empty());
                if (opencode) button(g_ui.api_browser, "Browser", true);
                button(g_ui.api_cancel, "Cancel", true);
            } else if (g_ui.oauth_code_mode) {
                bool grok = oauth_provider_kind(g_ui.oauth_session.provider) == "grok";
                text(card_x + 18, card_y + 16, grok ? "Grok verification" : "Gemini verification", 245, 245, 247, true);
                text(card_x + 18, card_y + 40, grok ? "Paste the code from the browser." : "Paste the code shown by Antigravity.", 142, 142, 147, false, true);
                g_ui.oauth_code_input_box = {card_x + 18, card_y + 68, 300, 32};
                draw_input_field(g_ui.oauth_code_input_box, masked_input_text(g_ui.oauth_code_input, 280), g_ui.oauth_code_input_focused);
                g_ui.oauth_code_ok = {card_x + 18, card_y + 112, 144, 30};
                g_ui.oauth_code_cancel = {card_x + 174, card_y + 112, 144, 30};
                button(g_ui.oauth_code_ok, "Verify", !g_ui.oauth_code_input.empty());
                button(g_ui.oauth_code_cancel, "Cancel", true);
            } else if (g_ui.settings_open) {
                text(card_x + 18, card_y + 16, "Settings", 245, 245, 247, true);
                std::string version = "v" + std::string(LLM_USAGE_TRAY_VERSION);
                auto version_size = measure_text(version, false, true);
                text(card_x + static_cast<float>(kCalloutWidth) - 18.0f - version_size.first, card_y + 20, version, 104, 104, 110, false, true);
                g_ui.settings_models_tab = {card_x + 18, card_y + 42, 116, 28};
                g_ui.settings_preferences_tab = {card_x + 142, card_y + 42, 116, 28};
                button_styled(g_ui.settings_models_tab, "Models", true, g_ui.settings_tab == 0 ? color(245, 245, 247) : color(142, 142, 147), true);
                button_styled(g_ui.settings_preferences_tab, "Settings", true, g_ui.settings_tab == 1 ? color(245, 245, 247) : color(142, 142, 147), true);
                for (int i = 0; i < kKindCount; ++i) { g_ui.settings_add[i] = {}; g_ui.settings_add_kind[i] = {}; }
                for (int i = 0; i < kProviderCount; ++i) g_ui.settings_remove[i] = {};
                int row_i = 0;
                auto draw_settings_row = [&](int slot, bool add) {
                    float y = card_y + static_cast<float>(kSettingsHeader + row_i * kSettingsRowHeight);
                    SDL_Color accent = provider_accent(slot);
                    draw_provider_glyph(card_x + 32, y + 22, slot, accent);
                    std::string title = provider_label(slot);
                    if (acct_of(slot) > 0) title += " " + std::to_string(acct_of(slot) + 1);
                    text(card_x + 48, y + 8, title, 245, 245, 247, true, true);
                    text(card_x + 48, y + 26, states[slot].logged_in ? (states[slot].account_label.empty() ? "Connected" : clip_text(states[slot].account_label, 110, false, true)) : "Not signed in", 142, 142, 147, false, true);
                    g_ui.settings_star[slot] = {card_x + 116, y + 10, 28, 28};
                    draw_star_icon(g_ui.settings_star[slot], g_ui.tray_main_model == slot);
                    g_ui.settings_toggle[slot] = {card_x + 156, y + 12, 36, 24};
                    aa_round_rect(g_ui.settings_toggle[slot], 12, enabled[slot] ? color(48, 209, 88) : color(58, 58, 62), enabled[slot] ? color(48, 209, 88) : color(58, 58, 62));
                    fill_round({g_ui.settings_toggle[slot].x + (enabled[slot] ? 18.0f : 4.0f), y + 16, 16, 16}, 8, 245, 245, 247);
                    g_ui.settings_action[slot] = {card_x + 198, y + 10, 52, 28};
                    button(g_ui.settings_action[slot], states[slot].logged_in ? "Out" : (kind_of(slot) == 2 || kind_of(slot) == 5 ? "Key" : "In"), !states[slot].busy);
                    if (add && states[slot].logged_in) {
                        g_ui.settings_add[kind_of(slot)] = {card_x + 256, y + 10, 30, 28};
                        button_styled(g_ui.settings_add[kind_of(slot)], "+", true, color(88, 220, 130), false);
                    }
                    g_ui.settings_remove[slot] = {card_x + 298, y + 10, 30, 28};
                    button_styled(g_ui.settings_remove[slot], "x", true, color(240, 104, 104), false);
                    ++row_i;
                };
                if (g_ui.settings_tab == 0) {
                    for (int i = 0; i < kKindCount; ++i) if (g_app.listed[i]) draw_settings_row(i, true);
                    for (int i = kKindCount; i < kMaxSlots; ++i) if (kind_of(i) >= 0) draw_settings_row(i, false);
                }
                float fill_y = card_y + static_cast<float>(kSettingsHeader + row_i * kSettingsRowHeight);
                if (g_ui.settings_tab == 1) {
                text(card_x + 18, fill_y + 8, g_ui.show_remaining ? "Show remaining" : "Show used", 245, 245, 247, true, true);
                g_ui.settings_fill_toggle = {card_x + 210, fill_y + 12, 36, 22};
                aa_round_rect(g_ui.settings_fill_toggle, 11, g_ui.show_remaining ? color(48, 209, 88) : color(58, 58, 62), g_ui.show_remaining ? color(48, 209, 88) : color(58, 58, 62));
                fill_round({g_ui.settings_fill_toggle.x + (g_ui.show_remaining ? 18.0f : 4.0f), fill_y + 15, 16, 16}, 8, 245, 245, 247);
                float interval_y = fill_y + 40;
                text(card_x + 18, interval_y + 8, "Refresh interval", 245, 245, 247, true, true);
                g_ui.settings_refresh_interval = {card_x + 210, interval_y + 4, 100, 30};
                cycle_button(g_ui.settings_refresh_interval, refresh_interval_label(g_ui.refresh_interval_seconds), &g_ui.settings_refresh_prev, &g_ui.settings_refresh_next);
                float scale_y = fill_y + 84;
                text(card_x + 18, scale_y + 8, "UI scale", 245, 245, 247, true, true);
                g_ui.settings_scale = {card_x + 210, scale_y + 4, 100, 30};
                cycle_button(g_ui.settings_scale, ui_scale_label(g_ui.ui_scale), &g_ui.settings_scale_prev, &g_ui.settings_scale_next);
                float time_y = fill_y + 128;
                text(card_x + 18, time_y + 8, "Time format", 245, 245, 247, true, true);
                g_ui.settings_time_format = {card_x + 210, time_y + 4, 100, 30};
                cycle_button(g_ui.settings_time_format, g_ui.use_24_hour ? "24-hour" : "12-hour", &g_ui.settings_time_prev, &g_ui.settings_time_next);
                float mode_y = fill_y + 172;
                text(card_x + 18, mode_y + 8, "Window mode", 245, 245, 247, true, true);
                g_ui.settings_window_mode = {card_x + 184, mode_y + 4, 124, 30};
                cycle_button(g_ui.settings_window_mode, g_ui.always_on_top ? "Always on top" : "Desktop widget", &g_ui.settings_window_prev, &g_ui.settings_window_next);
                float update_y = fill_y + 216;
                text(card_x + 18, update_y + 8, "Update checking", 245, 245, 247, true, true);
                g_ui.settings_update_toggle = {card_x + 156, update_y + 12, 36, 22};
                aa_round_rect(g_ui.settings_update_toggle, 11, g_ui.update_check_enabled ? color(48, 209, 88) : color(58, 58, 62), g_ui.update_check_enabled ? color(48, 209, 88) : color(58, 58, 62));
                fill_round({g_ui.settings_update_toggle.x + (g_ui.update_check_enabled ? 18.0f : 4.0f), update_y + 15, 16, 16}, 8, 245, 245, 247);
                g_ui.settings_check_updates = {card_x + 210, update_y + 4, 100, 30};
                button(g_ui.settings_check_updates, "Check now", true);
                float animation_y = fill_y + 260;
                text(card_x + 18, animation_y + 8, "Animations", 245, 245, 247, true, true);
                g_ui.settings_animation_toggle = {card_x + 210, animation_y + 12, 36, 22};
                aa_round_rect(g_ui.settings_animation_toggle, 11, g_ui.animations_enabled ? color(48, 209, 88) : color(58, 58, 62), g_ui.animations_enabled ? color(48, 209, 88) : color(58, 58, 62));
                fill_round({g_ui.settings_animation_toggle.x + (g_ui.animations_enabled ? 18.0f : 4.0f), animation_y + 15, 16, 16}, 8, 245, 245, 247);
                float tray_y = fill_y + 304;
                text(card_x + 18, tray_y + 8, "Tray icon", 245, 245, 247, true, true);
                g_ui.settings_tray_icon_mode = {card_x + 184, tray_y + 4, 124, 30};
                button(g_ui.settings_tray_icon_mode, g_ui.tray_icon_light ? "Light" : "Dark", true);
                } else {
                float add_y = fill_y + 8;
                int hidden_n = 0;
                for (int k = 0; k < kKindCount; ++k) {
                    if (g_app.listed[k]) continue;
                    if (hidden_n == 0) text(card_x + 18, add_y + 8, "Add model", 245, 245, 247, true, true);
                    g_ui.settings_add_kind[k] = {card_x + 110 + static_cast<float>(hidden_n * 36), add_y + 4, 32, 32};
                    aa_round_rect(g_ui.settings_add_kind[k], 8, color(36, 36, 38), color(58, 58, 62));
                    draw_provider_glyph(g_ui.settings_add_kind[k].x + 16, g_ui.settings_add_kind[k].y + 16, k, provider_accent(k));
                    ++hidden_n;
                }
                }
                g_ui.settings_refresh = {card_x + 18, card_y + card_h - 42, 150, 28};
                g_ui.settings_quit = {card_x + 178, card_y + card_h - 42, 140, 28};
                button(g_ui.settings_refresh, "Refresh all", true);
                button(g_ui.settings_quit, "Quit", true);
                if (g_ui.confirm_open && g_ui.confirm_index >= 0) {
                    Rect modal{card_x + 16, card_y + 108, 304, 148};
                    aa_round_rect(modal, 14, color(28, 28, 32), color(62, 62, 68));
                    text(modal.x + 16, modal.y + 16, "Remove " + std::string(provider_label(g_ui.confirm_index)) + "?", 245, 245, 247, true);
                    text(modal.x + 16, modal.y + 44, "This removes the model from the dock.", 174, 174, 178, false, true);
                    g_ui.confirm_delete = {modal.x + 16, modal.y + 92, 128, 30};
                    g_ui.confirm_cancel = {modal.x + 160, modal.y + 92, 128, 30};
                    button_styled(g_ui.confirm_delete, "Remove", true, color(240, 104, 104), true);
                    button(g_ui.confirm_cancel, "Cancel", true);
                } else {
                    g_ui.confirm_delete = {};
                    g_ui.confirm_cancel = {};
                }
            }
        }
    } else {
        for (int i = 0; i < kProviderCount; ++i) {
            if (!g_ui.model_open[i] || g_ui.card_window[i]) continue;
            float transition = model_transition_progress(i);
            Uint8 card_alpha = static_cast<Uint8>(std::clamp(transition * g_ui.left_anim, 0.0f, 1.0f) * 255.0f);
            float card_y = (model_is_snapped(i) && i == selected) ? g_ui.card_y_anim : callout_y_for(i);
            card_y += (1.0f - transition) * 4.0f;
            draw_model_card_content(i, callout_x_for(i), card_y, states[i], selected, card_alpha, !g_ui.model_detached[i]);
        }
    }
    g_ui.draw_opacity = 1.0f;
    SDL_RenderPresent(g_ui.renderer);
}

int card_index_for_window(SDL_WindowID window_id) {
    if (!window_id) return -1;
    for (int i = 0; i < kProviderCount; ++i) if (g_ui.card_window_id[i] == window_id) return i;
    return -1;
}

int meter_card_index_for_window(SDL_WindowID window_id) {
    if (!window_id) return -1;
    for (int i = 0; i < kProviderCount; ++i) if (g_ui.meter_card_window_id[i] == window_id) return i;
    return -1;
}

void card_event_logical(int index, SDL_Event event, float* x, float* y, SDL_Renderer* renderer) {
    SDL_Renderer* target = renderer ? renderer : (index >= 0 && index < kProviderCount ? g_ui.card_renderer[index] : nullptr);
    if (index < 0 || index >= kProviderCount || !target || !SDL_ConvertEventToRenderCoordinates(target, &event)) {
        *x = event.button.x;
        *y = event.button.y;
        return;
    }
    if (event.type == SDL_EVENT_MOUSE_MOTION) {
        *x = event.motion.x;
        *y = event.motion.y;
    } else {
        *x = event.button.x;
        *y = event.button.y;
    }
}

bool create_card_window(int index) {
    if (index < 0 || index >= kProviderCount) return false;
    if (g_ui.card_window[index] && g_ui.card_renderer[index]) return true;
    bool meter_window = g_ui.meter_pinned[index];
    int logical_width = meter_window ? kMeterWindowWidth : kCalloutWidth + kTailWidth;
    int logical_height = meter_window ? kMeterWindowHeight : callout_height_for(index) + 8;
    int width = static_cast<int>(std::round(logical_width * g_ui.panel_scale));
    int height = static_cast<int>(std::round(logical_height * g_ui.panel_scale));
    SDL_Window* window = SDL_CreateWindow("LLM Usage Tray Card", logical_width, logical_height,
        SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALWAYS_ON_TOP | SDL_WINDOW_TRANSPARENT | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window) return false;
    polish_tool_window(window);
    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    if (!renderer) {
        SDL_DestroyWindow(window);
        return false;
    }
    g_ui.card_window[index] = window;
    g_ui.card_renderer[index] = renderer;
    g_ui.card_window_id[index] = SDL_GetWindowID(window);
    g_ui.card_window_width[index] = width;
    g_ui.card_window_height[index] = height;
    SDL_SetWindowFocusable(window, !g_ui.always_on_top);
    SDL_SetWindowAlwaysOnTop(window, g_ui.always_on_top);
    SDL_SetWindowSize(window, width, height);
    SDL_SyncWindow(window);
    SDL_SetRenderLogicalPresentation(renderer, logical_width, logical_height, SDL_LOGICAL_PRESENTATION_STRETCH);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderVSync(renderer, 1);
    icons_load(renderer);
    icons_set_renderer(g_ui.renderer);
    return true;
}

bool create_meter_card_window(int index) {
    if (index < 0 || index >= kProviderCount) return false;
    if (g_ui.meter_card_window[index] && g_ui.meter_card_renderer[index]) return true;
    int logical_width = kCalloutWidth + kTailWidth;
    int logical_height = callout_height_for(index) + 8;
    int width = static_cast<int>(std::round(logical_width * g_ui.panel_scale));
    int height = static_cast<int>(std::round(logical_height * g_ui.panel_scale));
    SDL_Window* window = SDL_CreateWindow("LLM Usage Tray Card", logical_width, logical_height,
        SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALWAYS_ON_TOP | SDL_WINDOW_TRANSPARENT | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window) return false;
    polish_tool_window(window);
    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    if (!renderer) {
        SDL_DestroyWindow(window);
        return false;
    }
    g_ui.meter_card_window[index] = window;
    g_ui.meter_card_renderer[index] = renderer;
    g_ui.meter_card_window_id[index] = SDL_GetWindowID(window);
    g_ui.meter_card_window_width[index] = width;
    g_ui.meter_card_window_height[index] = height;
    SDL_SetWindowFocusable(window, !g_ui.always_on_top);
    SDL_SetWindowAlwaysOnTop(window, g_ui.always_on_top);
    SDL_SetWindowSize(window, width, height);
    SDL_SyncWindow(window);
    SDL_SetRenderLogicalPresentation(renderer, logical_width, logical_height, SDL_LOGICAL_PRESENTATION_STRETCH);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderVSync(renderer, 1);
    icons_load(renderer);
    icons_set_renderer(g_ui.renderer);
    return true;
}

void destroy_card_windows() {
    icons_set_renderer(g_ui.renderer);
    for (int i = 0; i < kProviderCount; ++i) {
        if (g_ui.card_renderer[i]) icons_unload_renderer(g_ui.card_renderer[i]);
        if (g_ui.card_renderer[i]) SDL_DestroyRenderer(g_ui.card_renderer[i]);
        if (g_ui.card_window[i]) SDL_DestroyWindow(g_ui.card_window[i]);
        g_ui.card_renderer[i] = nullptr;
        g_ui.card_window[i] = nullptr;
        g_ui.card_window_id[i] = 0;
        g_ui.card_window_visible[i] = false;
        g_ui.card_window_width[i] = 0;
        g_ui.card_window_height[i] = 0;
        if (g_ui.meter_card_renderer[i]) icons_unload_renderer(g_ui.meter_card_renderer[i]);
        if (g_ui.meter_card_renderer[i]) SDL_DestroyRenderer(g_ui.meter_card_renderer[i]);
        if (g_ui.meter_card_window[i]) SDL_DestroyWindow(g_ui.meter_card_window[i]);
        g_ui.meter_card_renderer[i] = nullptr;
        g_ui.meter_card_window[i] = nullptr;
        g_ui.meter_card_window_id[i] = 0;
        g_ui.meter_card_window_visible[i] = false;
        g_ui.meter_card_window_width[i] = 0;
        g_ui.meter_card_window_height[i] = 0;
    }
}

void card_window_position(int index, int* x, int* y, bool* tail_right) {
    if (g_ui.meter_pinned[index]) {
        if (x) *x = g_ui.meter_screen_x[index];
        if (y) *y = g_ui.meter_screen_y[index];
        if (tail_right) *tail_right = true;
        return;
    }
    float scale = std::max(0.01f, g_ui.panel_scale);
    float card_x = static_cast<float>(g_ui.dock_anchor_x) + (callout_floating(index) ? g_ui.model_off_x[index] : snap_off_x()) * scale;
    float card_y = static_cast<float>(g_ui.dock_anchor_y) + (callout_floating(index) ? g_ui.model_off_y[index] : snap_off_y(index)) * scale;
    bool right = static_cast<float>(g_ui.dock_anchor_x) + static_cast<float>(kDockWidth) * scale * 0.5f >= card_x + static_cast<float>(kCalloutWidth) * scale * 0.5f;
    if (x) *x = static_cast<int>(std::lround(card_x - (right ? 0.0f : static_cast<float>(kTailWidth) * scale)));
    if (y) *y = static_cast<int>(std::lround(card_y));
    if (tail_right) *tail_right = right;
    g_ui.card_local_x[index] = right || callout_floating(index) ? 0.0f : static_cast<float>(kTailWidth);
}

void meter_card_window_position(int index, int* x, int* y) {
    if (x) *x = g_ui.meter_card_screen_x[index];
    if (y) *y = g_ui.meter_card_screen_y[index];
}

void sync_card_windows() {
    bool wanted = !left_sheet_open();
    reassert_window_z_order(g_ui.window);
    for (int i = 0; i < kProviderCount; ++i) {
        bool show = !g_ui.meter_returning[i] && (g_ui.meter_pinned[i] || (wanted && g_ui.model_open[i] && (g_ui.visible || g_ui.model_pinned[i] || g_ui.model_detached[i])));
        if (!show) {
            if (g_ui.card_window_visible[i] && g_ui.card_window[i]) SDL_HideWindow(g_ui.card_window[i]);
            g_ui.card_window_visible[i] = false;
            continue;
        }
        if (!create_card_window(i)) continue;
        int x = 0, y = 0;
        bool tail_right = true;
        card_window_position(i, &x, &y, &tail_right);
        bool meter_window = g_ui.meter_pinned[i];
        int logical_width = meter_window ? kMeterWindowWidth : kCalloutWidth + kTailWidth;
        int logical_height = meter_window ? kMeterWindowHeight : callout_height_for(i) + 8;
        int width = static_cast<int>(std::round(logical_width * g_ui.panel_scale));
        int height = static_cast<int>(std::round(logical_height * g_ui.panel_scale));
        bool resized = g_ui.card_window_width[i] != width || g_ui.card_window_height[i] != height;
        bool moved = !g_ui.card_window_visible[i] || g_ui.card_window_x[i] != x || g_ui.card_window_y[i] != y;
        if (resized) {
            SDL_SetWindowSize(g_ui.card_window[i], width, height);
            SDL_SetRenderLogicalPresentation(g_ui.card_renderer[i], logical_width, logical_height, SDL_LOGICAL_PRESENTATION_STRETCH);
            g_ui.card_window_width[i] = width;
            g_ui.card_window_height[i] = height;
        }
        if (moved) {
            SDL_SetWindowPosition(g_ui.card_window[i], x, y);
            g_ui.card_window_x[i] = x;
            g_ui.card_window_y[i] = y;
        }
        if (resized || moved) SDL_SyncWindow(g_ui.card_window[i]);
        if (!g_ui.card_window_visible[i]) {
            SDL_ShowWindow(g_ui.card_window[i]);
            g_ui.card_window_visible[i] = true;
            SDL_RaiseWindow(g_ui.card_window[i]);
        }
        if (g_ui.card_raise_pending[i]) {
            SDL_RaiseWindow(g_ui.card_window[i]);
            g_ui.card_raise_pending[i] = false;
        }
        reassert_window_z_order(g_ui.card_window[i]);
    }
    for (int i = 0; i < kProviderCount; ++i) {
        if (!g_ui.meter_card_open[i]) {
            if (g_ui.meter_card_window_visible[i] && g_ui.meter_card_window[i]) SDL_HideWindow(g_ui.meter_card_window[i]);
            g_ui.meter_card_window_visible[i] = false;
            continue;
        }
        if (!create_meter_card_window(i)) continue;
        int x = 0, y = 0;
        meter_card_window_position(i, &x, &y);
        int logical_width = kCalloutWidth + kTailWidth;
        int logical_height = callout_height_for(i) + 8;
        int width = static_cast<int>(std::round(logical_width * g_ui.panel_scale));
        int height = static_cast<int>(std::round(logical_height * g_ui.panel_scale));
        SDL_Rect usable{};
        if (usable_bounds_for_point(x + width / 2, y + height / 2, &usable)) {
            clamp_window_to_usable(usable, width, height, &x, &y);
            g_ui.meter_card_screen_x[i] = x;
            g_ui.meter_card_screen_y[i] = y;
        }
        bool resized = g_ui.meter_card_window_width[i] != width || g_ui.meter_card_window_height[i] != height;
        bool moved = !g_ui.meter_card_window_visible[i] || g_ui.meter_card_window_x[i] != x || g_ui.meter_card_window_y[i] != y;
        if (resized) {
            SDL_SetWindowSize(g_ui.meter_card_window[i], width, height);
            SDL_SetRenderLogicalPresentation(g_ui.meter_card_renderer[i], logical_width, logical_height, SDL_LOGICAL_PRESENTATION_STRETCH);
            g_ui.meter_card_window_width[i] = width;
            g_ui.meter_card_window_height[i] = height;
        }
        if (moved) {
            SDL_SetWindowPosition(g_ui.meter_card_window[i], x, y);
            g_ui.meter_card_window_x[i] = x;
            g_ui.meter_card_window_y[i] = y;
        }
        if (resized || moved) SDL_SyncWindow(g_ui.meter_card_window[i]);
        if (!g_ui.meter_card_window_visible[i]) {
            SDL_ShowWindow(g_ui.meter_card_window[i]);
            g_ui.meter_card_window_visible[i] = true;
            SDL_RaiseWindow(g_ui.meter_card_window[i]);
        }
        reassert_window_z_order(g_ui.meter_card_window[i]);
    }
}

void raise_dragged_meter() {
    int index = g_ui.dragging_model;
    if (index < 0 || g_ui.dragging_meter_card || !g_ui.meter_pinned[index] || !g_ui.card_window_visible[index]) return;
#if defined(_WIN32)
    HWND meter = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(g_ui.card_window[index]), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    HWND dock = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(g_ui.window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    if (!meter || !dock) return;
    for (HWND above = GetWindow(meter, GW_HWNDPREV); above; above = GetWindow(above, GW_HWNDPREV)) {
        if (above != dock) continue;
        SetWindowPos(meter, g_ui.always_on_top ? HWND_TOPMOST : HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        break;
    }
#else
    SDL_RaiseWindow(g_ui.card_window[index]);
#endif
}

void draw_meter_content(int index, const ProviderState& state) {
    float opacity = std::clamp(g_ui.meter_anim[index], 0.0f, 1.0f);
    Uint8 alpha = static_cast<Uint8>(std::round(opacity * 255.0f));
    float cx = static_cast<float>(kMeterWindowWidth) * 0.5f;
    float cy = 31.0f;
    bool inactive = session_inactive(index, state.primary_used, state.primary_reset);
    double used = inactive ? 0.0 : display_percent(g_ui.used_anim[index]);
    draw_ring(cx + 1.5f, cy + 1.5f, 24.0f, used, color(0, 0, 0), opacity * 0.5f, color(0, 0, 0), 5.25f);
    SDL_Texture* glyph = icon_provider(std::max(0, kind_of(index)));
    if (glyph) {
        Uint8 shadow_alpha = static_cast<Uint8>(90.0f * opacity);
        SDL_SetTextureColorMod(glyph, 0, 0, 0);
        SDL_SetTextureAlphaMod(glyph, shadow_alpha);
        icons_draw(glyph, cx + 1.5f, cy + 1.5f, 18.0f);
        SDL_SetTextureColorMod(glyph, 255, 255, 255);
        SDL_SetTextureAlphaMod(glyph, 255);
    }
    float pulse = 1.0f;
    float phase = g_ui.animations_enabled ? std::fmod(g_ui.ring_time * 1.8f + static_cast<float>(index) * 1.7f, 6.2831853f) : 0.0f;
    float thickness = 4.75f;
    draw_ring(cx, cy, 23.0f, used, provider_accent(index), opacity, color(52, 52, 56), thickness, phase, pulse);
    draw_provider_glyph(cx, cy, index, provider_accent(index), alpha);
    std::string pct = state.logged_in && !inactive ? (std::to_string(static_cast<int>(std::round(used))) + "%") : "--";
    auto [tw, th] = measure_text(pct, false, true);
    float text_opacity = g_ui.draw_opacity;
    g_ui.draw_opacity = opacity * 0.6f;
    text(cx - tw * 0.5f + 1.0f, cy + 27.0f, pct, 0, 0, 0, false, true);
    g_ui.draw_opacity = text_opacity;
    text(cx - tw * 0.5f, cy + 26.0f, pct, static_cast<Uint8>(245.0f * opacity), static_cast<Uint8>(245.0f * opacity), static_cast<Uint8>(247.0f * opacity), false, true);
}

void draw_card_window(int index) {
    if (index < 0 || index >= kProviderCount || !g_ui.card_window_visible[index] || !g_ui.card_renderer[index]) return;
    ProviderState state;
    {
        std::lock_guard<std::mutex> lock(g_app.mutex);
        state = g_app.providers[index];
    }
    int selected = selected_provider();
    bool tail_right = true;
    int x = 0, y = 0;
    card_window_position(index, &x, &y, &tail_right);
    (void)x;
    (void)y;
    SDL_Renderer* previous = g_ui.renderer;
    float previous_scale = g_ui.render_scale;
    Rect previous_callout = g_ui.model_callout_rect[index];
    Rect previous_pin = g_ui.model_pin_button[index];
    Rect previous_callout_pin = g_ui.callout_pin_button;
    Rect previous_card = g_ui.callout_rect;
    float previous_opacity = g_ui.draw_opacity;
    g_ui.renderer = g_ui.card_renderer[index];
    g_ui.draw_opacity = 1.0f;
    icons_set_renderer(g_ui.renderer);
    int rw = 0, rh = 0;
    SDL_GetRenderOutputSize(g_ui.renderer, &rw, &rh);
    bool meter_window = g_ui.meter_pinned[index];
    float logical_width = static_cast<float>(meter_window ? kMeterWindowWidth : kCalloutWidth + kTailWidth);
    float logical_height = static_cast<float>(meter_window ? kMeterWindowHeight : callout_height_for(state) + 8);
    g_ui.render_scale = std::max(1.0f, std::max(rw / logical_width, rh / logical_height));
    set_color(0, 0, 0, 0);
    SDL_RenderClear(g_ui.renderer);
    if (meter_window) {
        draw_meter_content(index, state);
        g_ui.card_pin_button[index] = {};
    } else {
        float transition = g_ui.dragging_model == index ? 1.0f : model_transition_progress(index);
        Uint8 alpha = static_cast<Uint8>(std::clamp(transition * g_ui.left_anim, 0.0f, 1.0f) * 255.0f);
        float card_y = (1.0f - transition) * 4.0f;
        draw_model_card_content(index, g_ui.card_local_x[index], card_y, state, selected, alpha, !callout_floating(index), !callout_floating(index) ? std::optional<bool>(tail_right) : std::nullopt);
        g_ui.card_pin_button[index] = g_ui.model_pin_button[index];
    }
    SDL_RenderPresent(g_ui.renderer);
    g_ui.render_scale = previous_scale;
    g_ui.renderer = previous;
    g_ui.model_callout_rect[index] = previous_callout;
    g_ui.model_pin_button[index] = previous_pin;
    g_ui.callout_pin_button = previous_callout_pin;
    g_ui.callout_rect = previous_card;
    g_ui.draw_opacity = previous_opacity;
    icons_set_renderer(g_ui.renderer);
}

void draw_meter_card_window(int index) {
    if (index < 0 || index >= kProviderCount || !g_ui.meter_card_window_visible[index] || !g_ui.meter_card_renderer[index]) return;
    ProviderState state;
    {
        std::lock_guard<std::mutex> lock(g_app.mutex);
        state = g_app.providers[index];
    }
    int selected = selected_provider();
    SDL_Renderer* previous = g_ui.renderer;
    float previous_scale = g_ui.render_scale;
    Rect previous_callout = g_ui.model_callout_rect[index];
    Rect previous_pin = g_ui.model_pin_button[index];
    Rect previous_callout_pin = g_ui.callout_pin_button;
    Rect previous_card = g_ui.callout_rect;
    float previous_opacity = g_ui.draw_opacity;
    g_ui.renderer = g_ui.meter_card_renderer[index];
    g_ui.draw_opacity = 1.0f;
    icons_set_renderer(g_ui.renderer);
    int rw = 0, rh = 0;
    SDL_GetRenderOutputSize(g_ui.renderer, &rw, &rh);
    float logical_width = static_cast<float>(kCalloutWidth + kTailWidth);
    float logical_height = static_cast<float>(callout_height_for(state) + 8);
    g_ui.render_scale = std::max(1.0f, std::max(rw / logical_width, rh / logical_height));
    set_color(0, 0, 0, 0);
    SDL_RenderClear(g_ui.renderer);
    float transition = g_ui.dragging_meter_card ? 1.0f : model_transition_progress(index);
    Uint8 alpha = static_cast<Uint8>(std::clamp(transition, 0.0f, 1.0f) * 255.0f);
    draw_model_card_content(index, 0, (1.0f - transition) * 4.0f, state, selected, alpha, false);
    g_ui.card_pin_button[index] = g_ui.model_pin_button[index];
    SDL_RenderPresent(g_ui.renderer);
    g_ui.render_scale = previous_scale;
    g_ui.renderer = previous;
    g_ui.model_callout_rect[index] = previous_callout;
    g_ui.model_pin_button[index] = previous_pin;
    g_ui.callout_pin_button = previous_callout_pin;
    g_ui.callout_rect = previous_card;
    g_ui.draw_opacity = previous_opacity;
    icons_set_renderer(g_ui.renderer);
}

void draw_card_windows() {
    for (int i = 0; i < kProviderCount; ++i) if (g_ui.model_open[i] || g_ui.meter_pinned[i]) draw_card_window(i);
    for (int i = 0; i < kProviderCount; ++i) if (g_ui.meter_card_open[i]) draw_meter_card_window(i);
}

void begin_card_drag(int index) {
    if (index < 0 || index >= kProviderCount) return;
    g_ui.model_detached[index] = true;
    g_ui.dragging_model = index;
    g_ui.drag_layout_ready = true;
    sync_card_windows();
}

bool global_point_in_dock(float x, float y) {
    if (!g_ui.visible || !g_ui.window) return false;
    int wx = 0, wy = 0;
    SDL_GetWindowPosition(g_ui.window, &wx, &wy);
    float lx = 0, ly = 0;
    window_to_logical(x - static_cast<float>(wx), y - static_cast<float>(wy), &lx, &ly);
    return contains(g_ui.dock_rect, lx, ly);
}

bool global_point_near_dock(float x, float y) {
    if (!g_ui.visible || !g_ui.window) return false;
    int wx = 0, wy = 0;
    SDL_GetWindowPosition(g_ui.window, &wx, &wy);
    float lx = 0, ly = 0;
    window_to_logical(x - static_cast<float>(wx), y - static_cast<float>(wy), &lx, &ly);
    float nearest_x = std::clamp(lx, g_ui.dock_rect.x, g_ui.dock_rect.x + g_ui.dock_rect.w);
    float nearest_y = std::clamp(ly, g_ui.dock_rect.y, g_ui.dock_rect.y + g_ui.dock_rect.h);
    float dx = lx - nearest_x;
    float dy = ly - nearest_y;
    return dx * dx + dy * dy <= 42.0f * 42.0f;
}

void begin_meter_return(int index) {
    if (index < 0 || index >= kProviderCount || !g_ui.meter_pinned[index] || g_ui.meter_returning[index]) return;
    g_ui.meter_returning[index] = true;
    g_ui.meter_drop_hover[index] = false;
    g_ui.meter_card_open[index] = false;
    g_ui.model_open[index] = false;
    g_ui.model_detached[index] = false;
    if (g_ui.card_window[index] && g_ui.card_window_visible[index]) {
        SDL_HideWindow(g_ui.card_window[index]);
        g_ui.card_window_visible[index] = false;
    }
    if (g_ui.dragging_model == index) {
        g_ui.dragging_model = -1;
        g_ui.dragging_meter_card = false;
        g_ui.drag_layout_ready = false;
    }
}

void open_meter_card(int index) {
    if (index < 0 || index >= kProviderCount || !g_ui.meter_pinned[index]) return;
    float scale = std::max(0.01f, g_ui.panel_scale);
    int meter_x = g_ui.meter_screen_x[index];
    int meter_y = g_ui.meter_screen_y[index];
    int meter_width = static_cast<int>(std::lround(static_cast<float>(kMeterWindowWidth) * scale));
    int meter_height = static_cast<int>(std::lround(static_cast<float>(kMeterWindowHeight) * scale));
    int card_width = static_cast<int>(std::lround(static_cast<float>(kCalloutWidth + kTailWidth) * scale));
    int card_height = static_cast<int>(std::lround(static_cast<float>(callout_height_for(index) + 8) * scale));
    int gap = std::max(8, static_cast<int>(std::lround(10.0f * scale)));
    int right_x = meter_x + meter_width + gap;
    int left_x = meter_x - card_width - gap;
    int card_x = right_x;
    int card_y = meter_y + (meter_height - card_height) / 2;
    SDL_Rect usable{};
    bool has_usable = usable_bounds_for_point(meter_x + meter_width / 2, meter_y + meter_height / 2, &usable);
    if (has_usable) {
        bool right_fits = right_x + card_width <= usable.x + usable.w;
        bool left_fits = left_x >= usable.x;
        if (!right_fits && left_fits) card_x = left_x;
        else if (!right_fits && !left_fits && meter_x - usable.x > usable.x + usable.w - (meter_x + meter_width)) card_x = left_x;
        clamp_window_to_usable(usable, card_width, card_height, &card_x, &card_y);
    }
    {
        std::lock_guard<std::mutex> lock(g_app.mutex);
        g_app.selected = index;
    }
    g_ui.meter_card_open[index] = true;
    g_ui.meter_returning[index] = false;
    g_ui.model_open[index] = true;
    g_ui.model_pinned[index] = false;
    g_ui.model_detached[index] = true;
    g_ui.meter_card_screen_x[index] = card_x;
    g_ui.meter_card_screen_y[index] = card_y;
    g_ui.model_off_x[index] = (static_cast<float>(card_x) - static_cast<float>(g_ui.dock_anchor_x)) / scale;
    g_ui.model_off_y[index] = (static_cast<float>(card_y) - static_cast<float>(g_ui.dock_anchor_y)) / scale;
    g_ui.card_raise_pending[index] = true;
    g_ui.drag_moved = false;
    sync_callout_open();
    apply_layout();
    sync_card_windows();
    if (g_ui.meter_card_window[index]) SDL_RaiseWindow(g_ui.meter_card_window[index]);
}

void close_meter_card(int index) {
    if (index < 0 || index >= kProviderCount || !g_ui.meter_card_open[index]) return;
    g_ui.meter_card_open[index] = false;
    g_ui.model_open[index] = false;
    g_ui.model_detached[index] = false;
    g_ui.card_raise_pending[index] = false;
    sync_callout_open();
    apply_layout();
    sync_card_windows();
}

void end_meter_drag(int index) {
    if (index < 0 || index >= kProviderCount || g_ui.dragging_model != index) return;
    float gx = 0, gy = 0;
    SDL_GetGlobalMouseState(&gx, &gy);
    bool to_dock = global_point_near_dock(gx, gy);
    if (!to_dock) g_ui.meter_drop_hover[index] = false;
    bool click = !g_ui.drag_moved;
    if (click) {
        g_ui.dragging_model = -1;
        g_ui.drag_layout_ready = false;
        if (g_ui.meter_card_open[index]) close_meter_card(index);
        else open_meter_card(index);
        return;
    }
    if (to_dock) {
        insert_meter_at_dock_y(index, (gy - g_ui.dock_anchor_y) / std::max(0.01f, g_ui.panel_scale) + g_ui.dock_oy);
        begin_meter_return(index);
        save_layout();
    }
    g_ui.dragging_model = -1;
    g_ui.drag_layout_ready = false;
    g_ui.drag_moved = false;
    sync_card_windows();
    apply_layout();
}

void end_card_drag(int index) {
    if (index < 0 || index >= kProviderCount || g_ui.dragging_model != index) return;
    if (g_ui.meter_pinned[index] && !g_ui.dragging_meter_card) {
        end_meter_drag(index);
        return;
    }
    g_ui.dragging_model = -1;
    g_ui.drag_layout_ready = false;
    float dx = g_ui.model_off_x[index] - snap_off_x();
    float dy = g_ui.model_off_y[index] - snap_off_y(index);
    if (!g_ui.model_pinned[index] && dx * dx + dy * dy <= 400.0f) {
        g_ui.model_detached[index] = false;
        g_ui.model_off_x[index] = snap_off_x();
        g_ui.model_off_y[index] = snap_off_y(index);
    }
    apply_layout();
    sync_card_windows();
}

bool handle_schedule_click(int index, float x, float y) {
    if (!g_ui.schedule_input || g_ui.schedule_slot != index) return false;
    if (contains(g_ui.schedule_ok, x, y)) { if (!g_ui.schedule_text.empty()) submit_schedule_input(); }
    else if (contains(g_ui.schedule_cancel, x, y)) close_schedule_input();
    return true;
}

void handle_card_mouse_down(int index, float x, float y) {
    if (index < 0 || index >= kProviderCount) return;
    if (handle_schedule_click(index, x, y)) return;
    if (!g_ui.meter_pinned[index] && contains(g_ui.card_warm_button[index], x, y)) { warm_async_for(index); return; }
    SDL_CaptureMouse(true);
    if (g_ui.meter_pinned[index]) {
        if (g_ui.meter_returning[index]) return;
        float gx = 0, gy = 0;
        SDL_GetGlobalMouseState(&gx, &gy);
        float scale = std::max(0.01f, g_ui.panel_scale);
        g_ui.meter_press_x = gx;
        g_ui.meter_press_y = gy;
        g_ui.drag_moved = false;
        g_ui.meter_drop_hover[index] = false;
        g_ui.grab_x = static_cast<int>(std::round(x));
        g_ui.grab_y = static_cast<int>(std::round(y));
        g_ui.meter_screen_x[index] = static_cast<int>(std::lround(gx - static_cast<float>(g_ui.grab_x) * scale));
        g_ui.meter_screen_y[index] = static_cast<int>(std::lround(gy - static_cast<float>(g_ui.grab_y) * scale));
        g_ui.dragging_model = index;
        g_ui.drag_layout_ready = true;
        SDL_RaiseWindow(g_ui.card_window[index]);
        return;
    }
    if (contains(g_ui.card_pin_button[index], x, y)) {
        toggle_model_pin(index);
        return;
    }
    float gx = 0, gy = 0;
    SDL_GetGlobalMouseState(&gx, &gy);
    float scale = std::max(0.01f, g_ui.panel_scale);
    g_ui.grab_x = static_cast<int>(std::round(x - g_ui.card_local_x[index]));
    g_ui.grab_y = static_cast<int>(std::round(y));
    g_ui.model_off_x[index] = (gx - static_cast<float>(g_ui.grab_x) * scale - static_cast<float>(g_ui.dock_anchor_x)) / scale;
    g_ui.model_off_y[index] = (gy - static_cast<float>(g_ui.grab_y) * scale - static_cast<float>(g_ui.dock_anchor_y)) / scale;
    begin_card_drag(index);
}

void handle_card_mouse_up(int index) {
    SDL_CaptureMouse(false);
    end_card_drag(index);
}

void handle_meter_card_mouse_down(int index, float x, float y) {
    if (index < 0 || index >= kProviderCount || !g_ui.meter_card_open[index]) return;
    if (handle_schedule_click(index, x, y)) return;
    if (contains(g_ui.card_warm_button[index], x, y)) { warm_async_for(index); return; }
    SDL_CaptureMouse(true);
    if (contains(g_ui.card_pin_button[index], x, y)) {
        toggle_model_pin(index);
        return;
    }
    float gx = 0, gy = 0;
    SDL_GetGlobalMouseState(&gx, &gy);
    float scale = std::max(0.01f, g_ui.panel_scale);
    g_ui.meter_press_x = gx;
    g_ui.meter_press_y = gy;
    g_ui.drag_moved = false;
    g_ui.grab_x = static_cast<int>(std::round(x));
    g_ui.grab_y = static_cast<int>(std::round(y));
    g_ui.meter_card_screen_x[index] = static_cast<int>(std::lround(gx - static_cast<float>(g_ui.grab_x) * scale));
    g_ui.meter_card_screen_y[index] = static_cast<int>(std::lround(gy - static_cast<float>(g_ui.grab_y) * scale));
    g_ui.dragging_model = index;
    g_ui.dragging_meter_card = true;
    g_ui.drag_layout_ready = true;
    SDL_RaiseWindow(g_ui.meter_card_window[index]);
}

void handle_meter_card_mouse_up(int index) {
    SDL_CaptureMouse(false);
    if (index < 0 || index >= kProviderCount || g_ui.dragging_model != index || !g_ui.dragging_meter_card) return;
    g_ui.dragging_model = -1;
    g_ui.dragging_meter_card = false;
    g_ui.drag_layout_ready = false;
    g_ui.drag_moved = false;
    sync_card_windows();
}

void recall_meters() {
    bool changed = false;
    for (int i = 0; i < kProviderCount; ++i) {
        if (!g_ui.meter_pinned[i] || g_ui.meter_returning[i]) continue;
        begin_meter_return(i);
        changed = true;
    }
    if (!changed) return;
    apply_layout();
    sync_card_windows();
}

void on_tray_show(void*, SDL_TrayEntry*) { g_show_requested = true; }
void on_tray_refresh(void*, SDL_TrayEntry*) { g_refresh_requested = true; }
void on_tray_warm(void*, SDL_TrayEntry*) { g_warm_requested = true; }
void on_tray_recall(void*, SDL_TrayEntry*) { recall_meters(); }
void on_tray_quit(void*, SDL_TrayEntry*) { g_quit = true; }
void on_tray_icon_style(void*, SDL_TrayEntry* entry) {
    g_ui.tray_icon_light = !g_ui.tray_icon_light;
    if (entry) SDL_SetTrayEntryChecked(entry, g_ui.tray_icon_light);
    save_layout();
    sync_tray_icon();
}

bool on_tray_left_click(void*, SDL_Tray*) {
    g_tray_toggle_requested = true;
    return false;
}

bool on_tray_right_click(void*, SDL_Tray*) {
    g_show_requested = true;
    return false;
}

void draw_tray_meter_mark(SDL_Surface* surface, int provider_index, int progress) {
    int size = surface->w;
    if (progress >= 0) {
        static const char* large[10][7] = {
            {"01110", "10001", "10011", "10101", "11001", "10001", "01110"},
            {"00100", "01100", "00100", "00100", "00100", "00100", "01110"},
            {"01110", "10001", "00001", "00010", "00100", "01000", "11111"},
            {"11110", "00001", "00001", "01110", "00001", "00001", "11110"},
            {"00010", "00110", "01010", "10010", "11111", "00010", "00010"},
            {"11111", "10000", "10000", "11110", "00001", "00001", "11110"},
            {"01110", "10000", "10000", "11110", "10001", "10001", "01110"},
            {"11111", "00001", "00010", "00100", "01000", "01000", "01000"},
            {"01110", "10001", "10001", "01110", "10001", "10001", "01110"},
            {"01110", "10001", "10001", "01111", "00001", "00001", "01110"}
        };
        static const char* small[10][5] = {
            {"111", "101", "101", "101", "111"}, {"010", "110", "010", "010", "111"}, {"110", "001", "010", "100", "111"},
            {"110", "001", "010", "001", "110"}, {"101", "101", "111", "001", "001"}, {"111", "100", "110", "001", "110"},
            {"011", "100", "111", "101", "111"}, {"111", "001", "010", "010", "010"}, {"111", "101", "111", "101", "111"},
            {"111", "101", "111", "001", "110"}
        };
        std::string digits = std::to_string(progress);
        bool compact = digits.size() >= 3;
        int glyph_width = compact ? 3 : 5;
        int glyph_height = compact ? 5 : 7;
        int spacing = compact ? 1 : 1;
        int scale = std::max(1, size / 16);
        float ring_radius = static_cast<float>(size) * 0.43f;
        float ring_thickness = std::max(1.0f, static_cast<float>(size) * 0.09f);
        int max_text = std::max(1, static_cast<int>(std::lround(2.0f * (ring_radius - ring_thickness * 0.5f))));
        while (scale > 1 && (static_cast<int>(digits.size()) * glyph_width + (static_cast<int>(digits.size()) - 1) * spacing) * scale > max_text) --scale;
        int width = (static_cast<int>(digits.size()) * glyph_width + (static_cast<int>(digits.size()) - 1) * spacing) * scale;
        int height = glyph_height * scale;
        auto* pixels = static_cast<Uint32*>(surface->pixels);
        int stride = surface->pitch / static_cast<int>(sizeof(Uint32));
        Uint32 white = SDL_MapSurfaceRGBA(surface, 245, 245, 247, 255);
        int origin_x = (size - width) / 2;
        int origin_y = (size - height) / 2;
        for (std::size_t digit = 0; digit < digits.size(); ++digit) {
            int value = digits[digit] - '0';
            for (int row = 0; row < glyph_height; ++row) for (int col = 0; col < glyph_width; ++col) {
                bool on = compact ? small[value][row][col] == '1' : large[value][row][col] == '1';
                if (!on) continue;
                for (int sy = 0; sy < scale; ++sy) for (int sx = 0; sx < scale; ++sx) pixels[(origin_y + row * scale + sy) * stride + origin_x + static_cast<int>(digit) * (glyph_width + spacing) * scale + col * scale + sx] = white;
            }
        }
        return;
    }
    if (!g_ui.font_small_bold) return;
    float previous_size = TTF_GetFontSize(g_ui.font_small_bold);
    std::string label = provider_label(provider_index);
    std::string mark = progress >= 0 ? std::to_string(progress) : (label.empty() ? "?" : label.substr(0, 1));
    float font_scale = mark.size() >= 3 ? 0.48f : 0.68f;
    TTF_SetFontSize(g_ui.font_small_bold, static_cast<float>(size) * font_scale);
    SDL_Surface* glyph = TTF_RenderText_Blended(g_ui.font_small_bold, mark.c_str(), mark.size(), color(245, 245, 247));
    if (!glyph) {
        TTF_SetFontSize(g_ui.font_small_bold, previous_size);
        return;
    }
    float ring_radius = static_cast<float>(size) * 0.43f;
    float ring_thickness = std::max(1.0f, static_cast<float>(size) * 0.09f);
    float text_margin = size <= 24 ? 1.0f : 8.0f;
    int max_text_size = std::max(1, static_cast<int>(std::lround(2.0f * (ring_radius - ring_thickness * 0.5f) - text_margin)));
    auto fit = [&](SDL_Surface* input) {
        if (input->w <= max_text_size && input->h <= max_text_size) return input;
        float factor = std::min(static_cast<float>(max_text_size) / static_cast<float>(input->w), static_cast<float>(max_text_size) / static_cast<float>(input->h));
        SDL_Surface* scaled = SDL_ScaleSurface(input, std::max(1, static_cast<int>(std::lround(input->w * factor))), std::max(1, static_cast<int>(std::lround(input->h * factor))), SDL_SCALEMODE_LINEAR);
        SDL_DestroySurface(input);
        return scaled;
    };
    glyph = fit(glyph);
    if (!glyph) {
        TTF_SetFontSize(g_ui.font_small_bold, previous_size);
        return;
    }
    SDL_Rect dst{(size - glyph->w) / 2, (size - glyph->h) / 2 - 1, glyph->w, glyph->h};
    SDL_BlitSurface(glyph, nullptr, surface, &dst);
    SDL_DestroySurface(glyph);
    TTF_SetFontSize(g_ui.font_small_bold, previous_size);
}

void draw_tray_meter_surface(SDL_Surface* surface, int provider_index, int progress) {
    int size = surface->w;
    auto* pixels = static_cast<Uint32*>(surface->pixels);
    int stride = surface->pitch / static_cast<int>(sizeof(Uint32));
    SDL_Color accent = provider_accent(provider_index);
    SDL_Color track = color(58, 58, 64);
    float cx = static_cast<float>(size) * 0.5f;
    float cy = static_cast<float>(size) * 0.5f;
    float radius = static_cast<float>(size) * 0.40f;
    float thickness = std::max(1.75f, static_cast<float>(size) * 0.13f);
    float sweep = progress >= 0 ? static_cast<float>(std::clamp(progress, 0, 100) / 100.0 * 6.2831853) : 0.0f;
    for (int py = 0; py < size; ++py) {
        for (int px = 0; px < size; ++px) {
            float dx = static_cast<float>(px) + 0.5f - cx;
            float dy = static_cast<float>(py) + 0.5f - cy;
            float distance = std::sqrt(dx * dx + dy * dy);
            float coverage = std::clamp(thickness * 0.5f + 0.45f - std::abs(distance - radius), 0.0f, 1.0f);
            if (coverage <= 0.01f) continue;
            float angle = std::atan2(dx, -dy);
            if (angle < 0) angle += 6.2831853f;
            bool active = progress > 0 && (progress >= 100 || angle <= sweep);
            SDL_Color c = active ? accent : track;
            pixels[py * stride + px] = SDL_MapSurfaceRGBA(surface, c.r, c.g, c.b, static_cast<Uint8>(coverage * 255.0f));
        }
    }
}

void draw_app_mark_surface(SDL_Surface* surface, bool light, int provider_index = -1, int progress = -1) {
    int size = surface->w;
    SDL_Color background = light ? color(247, 247, 248) : color(18, 18, 20);
    SDL_Color primary = light ? color(28, 28, 32) : color(245, 245, 247);
    SDL_Color secondary = light ? color(140, 140, 146) : color(205, 205, 210);
    fill_surface_round(surface, size, size, std::max(3, size / 5), SDL_MapSurfaceRGBA(surface, background.r, background.g, background.b, 255));
    auto* pixels = static_cast<Uint32*>(surface->pixels);
    int stride = surface->pitch / static_cast<int>(sizeof(Uint32));
    float center = static_cast<float>(size) * 0.5f;
    auto ring = [&](float radius, float thickness, SDL_Color c, float sweep = -1.0f, SDL_Color track = color(0, 0, 0)) {
        for (int py = 0; py < size; ++py) for (int px = 0; px < size; ++px) {
            float dx = static_cast<float>(px) + 0.5f - center;
            float dy = static_cast<float>(py) + 0.5f - center;
            float distance = std::sqrt(dx * dx + dy * dy);
            float coverage = std::clamp(thickness * 0.5f + 0.45f - std::abs(distance - radius), 0.0f, 1.0f);
            if (coverage <= 0.01f) continue;
            float angle = std::atan2(dx, -dy);
            if (angle < 0) angle += 6.2831853f;
            if (angle < 0.20f || angle > 6.2831853f - 0.20f) continue;
            SDL_Color draw = c;
            if (sweep >= 0.0f && angle > sweep) draw = track;
            float inverse = 1.0f - coverage;
            SDL_Color blended{static_cast<Uint8>(draw.r * coverage + background.r * inverse), static_cast<Uint8>(draw.g * coverage + background.g * inverse), static_cast<Uint8>(draw.b * coverage + background.b * inverse), 255};
            pixels[py * stride + px] = SDL_MapSurfaceRGBA(surface, blended.r, blended.g, blended.b, 255);
        }
    };
    float stroke = std::max(1.25f, static_cast<float>(size) * 0.10f);
    if (provider_index >= 0) {
        SDL_Color active = provider_accent(provider_index);
        if (light && active.r > 210 && active.g > 210 && active.b > 210) active = primary;
        SDL_Color track = light ? color(165, 165, 171) : color(58, 58, 64);
        float sweep = progress >= 0 ? static_cast<float>(std::clamp(progress, 0, 100) / 100.0 * 6.2831853) : 0.0f;
        ring(size * 0.39f, stroke, active, sweep, track);
    } else ring(size * 0.39f, stroke, primary);
    ring(size * 0.27f, stroke * 0.9f, secondary);
    ring(size * 0.15f, stroke * 0.9f, primary);
}

int tray_icon_size() {
#if defined(_WIN32)
    return std::max(kTrayIconBaseSize, GetSystemMetrics(SM_CXSMICON));
#else
    return kTrayIconBaseSize;
#endif
}

int tray_icon_render_size() { return std::max(32, tray_icon_size() * 4); }

void sync_window_app_icon() {
    if (!g_ui.window || (g_ui.window_icon_cached && g_ui.tray_icon_cached_light == g_ui.tray_icon_light)) return;
    int size = tray_icon_render_size();
    SDL_Surface* icon = SDL_CreateSurface(size, size, SDL_PIXELFORMAT_RGBA32);
    if (!icon) return;
    SDL_ClearSurface(icon, 0, 0, 0, 0);
    draw_app_mark_surface(icon, g_ui.tray_icon_light);
    SDL_SetWindowIcon(g_ui.window, icon);
    SDL_DestroySurface(icon);
    g_ui.window_icon_cached = true;
}

SDL_Surface* make_icon_surface(int size, int provider_index = -1, int progress = -1) {
    SDL_Surface* icon = SDL_CreateSurface(size, size, SDL_PIXELFORMAT_RGBA32);
    if (!icon) return nullptr;
    SDL_ClearSurface(icon, 0, 0, 0, 0);
    if (provider_index >= 0) {
        draw_app_mark_surface(icon, g_ui.tray_icon_light, provider_index, progress);
    } else {
        draw_app_mark_surface(icon, g_ui.tray_icon_light);
    }
    return icon;
}

void create_tray() {
    g_ui.icon = make_icon_surface(tray_icon_render_size());
    sync_window_app_icon();
#ifdef SDL_PROP_TRAY_CREATE_LEFTCLICK_CALLBACK_POINTER
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_TRAY_CREATE_ICON_POINTER, g_ui.icon);
    SDL_SetStringProperty(props, SDL_PROP_TRAY_CREATE_TOOLTIP_STRING, "LLM Usage Tray");
    SDL_SetPointerProperty(props, SDL_PROP_TRAY_CREATE_LEFTCLICK_CALLBACK_POINTER, reinterpret_cast<void*>(on_tray_left_click));
    g_ui.tray = SDL_CreateTrayWithProperties(props);
    SDL_DestroyProperties(props);
#else
    g_ui.tray = SDL_CreateTray(g_ui.icon, "LLM Usage Tray");
#endif
    if (g_ui.tray) {
        SDL_TrayMenu* menu = SDL_CreateTrayMenu(g_ui.tray);
        SDL_TrayEntry* show = menu ? SDL_InsertTrayEntryAt(menu, -1, "Show", SDL_TRAYENTRY_BUTTON) : nullptr;
        if (show) SDL_SetTrayEntryCallback(show, on_tray_show, nullptr);
        SDL_TrayEntry* refresh = menu ? SDL_InsertTrayEntryAt(menu, -1, "Refresh", SDL_TRAYENTRY_BUTTON) : nullptr;
        if (refresh) SDL_SetTrayEntryCallback(refresh, on_tray_refresh, nullptr);
        SDL_TrayEntry* style = menu ? SDL_InsertTrayEntryAt(menu, -1, "Light tray icon", SDL_TRAYENTRY_CHECKBOX | (g_ui.tray_icon_light ? SDL_TRAYENTRY_CHECKED : 0)) : nullptr;
        if (style) {
            g_ui.tray_icon_style_entry = style;
            SDL_SetTrayEntryCallback(style, on_tray_icon_style, nullptr);
        }
        SDL_TrayEntry* recall = menu ? SDL_InsertTrayEntryAt(menu, -1, "Recall meters", SDL_TRAYENTRY_BUTTON) : nullptr;
        if (recall) SDL_SetTrayEntryCallback(recall, on_tray_recall, nullptr);
        SDL_TrayEntry* quit = menu ? SDL_InsertTrayEntryAt(menu, -1, "Quit", SDL_TRAYENTRY_BUTTON) : nullptr;
        if (quit) SDL_SetTrayEntryCallback(quit, on_tray_quit, nullptr);
    }
}

void sync_tray_icon() {
    int model = g_ui.tray_main_model;
    if (model >= 0 && !slot_live(model)) {
        g_ui.tray_main_model = -1;
        model = -1;
    }
    bool logged = false;
    int percent = -1;
    if (model >= 0) {
        std::lock_guard<std::mutex> lock(g_app.mutex);
        const auto& state = g_app.providers[model];
        logged = state.logged_in;
        if (logged && !session_inactive(model, state.primary_used, state.primary_reset)) percent = static_cast<int>(std::round(display_percent(state.primary_used)));
    }
    if (model == g_ui.tray_icon_model && percent == g_ui.tray_icon_percent && logged == g_ui.tray_icon_logged && g_ui.tray_icon_remaining == g_ui.show_remaining && g_ui.tray_icon_cached_light == g_ui.tray_icon_light) return;
    SDL_Surface* next = make_icon_surface(tray_icon_render_size(), model, percent);
    if (!next) return;
    SDL_Surface* previous = g_ui.icon;
    g_ui.icon = next;
    if (g_ui.tray) SDL_SetTrayIcon(g_ui.tray, next);
    sync_window_app_icon();
    if (g_ui.tray) {
        std::string tooltip = "LLM Usage Tray";
        if (model >= 0) tooltip = std::string(provider_label(model)) + (percent >= 0 ? " - " + std::to_string(percent) + (g_ui.show_remaining ? "% remaining" : "% used") : " - no usage yet");
        SDL_SetTrayTooltip(g_ui.tray, tooltip.c_str());
    }
    if (previous) SDL_DestroySurface(previous);
    g_ui.tray_icon_model = model;
    g_ui.tray_icon_percent = percent;
    g_ui.tray_icon_logged = logged;
    g_ui.tray_icon_remaining = g_ui.show_remaining;
    g_ui.tray_icon_cached_light = g_ui.tray_icon_light;
}

void save_layout() {
    std::string json = "{";
    {
        std::lock_guard<std::mutex> lock(g_app.mutex);
        json += "\"selected\":" + std::to_string(g_app.selected);
        for (int i = 0; i < kKindCount; ++i) json += ",\"l" + std::to_string(i) + "\":" + (g_app.listed[i] ? "1" : "0");
        for (int i = 0; i < kProviderCount; ++i) {
            json += ",\"e" + std::to_string(i) + "\":" + (g_app.enabled[i] ? "1" : "0");
            json += ",\"sk" + std::to_string(i) + "\":" + std::to_string(g_app.slot_kind[i]);
            json += ",\"sa" + std::to_string(i) + "\":" + std::to_string(g_app.slot_acct[i]);
            json += ",\"o" + std::to_string(i) + "\":" + std::to_string(g_app.dock_order[i]);
            json += ",\"wa" + std::to_string(i) + "\":" + (g_app.providers[i].warm_auto ? "1" : "0");
        }
    }
    json += ",\"remain\":" + std::string(g_ui.show_remaining ? "1" : "0");
    json += ",\"refresh_seconds\":" + std::to_string(g_ui.refresh_interval_seconds);
    json += ",\"ui_scale\":" + std::to_string(g_ui.ui_scale);
    json += ",\"time_24h\":" + std::string(g_ui.use_24_hour ? "1" : "0");
    json += ",\"always_on_top\":" + std::string(g_ui.always_on_top ? "1" : "0");
    json += ",\"tray_main\":" + std::to_string(g_ui.tray_main_model);
    json += ",\"tray_light\":" + std::string(g_ui.tray_icon_light ? "1" : "0");
    json += ",\"settings_tab\":" + std::to_string(g_ui.settings_tab);
    json += ",\"animations\":" + std::string(g_ui.animations_enabled ? "1" : "0");
    json += ",\"update_check\":" + std::string(g_ui.update_check_enabled ? "1" : "0");
    json += ",\"update_ignored\":\"" + json_escape(g_ui.update_ignored_version) + "\"";
    json += "}";
    try { credential_save_named("layout", json); } catch (const std::exception&) { }
}

void start_update_check(bool manual) {
    if (!manual && !g_ui.update_check_enabled) return;
    {
        std::lock_guard<std::mutex> lock(g_update_check.mutex);
        if (g_update_check.in_flight) return;
        g_update_check.in_flight = true;
        g_update_check.complete = false;
        g_update_check.manual = manual;
        g_update_check.info.reset();
    }
    std::thread([] {
        try {
            std::optional<UpdateInfo> info = check_for_update();
            std::lock_guard<std::mutex> lock(g_update_check.mutex);
            g_update_check.info = std::move(info);
            g_update_check.complete = true;
            g_update_check.in_flight = false;
        } catch (const std::exception& error) {
            diagnostics_log("update check error=" + std::string(error.what()));
            std::lock_guard<std::mutex> lock(g_update_check.mutex);
            g_update_check.info.reset();
            g_update_check.complete = true;
            g_update_check.in_flight = false;
        }
    }).detach();
}

void poll_update_check_result() {
    std::optional<UpdateInfo> info;
    bool manual = false;
    {
        std::lock_guard<std::mutex> lock(g_update_check.mutex);
        if (!g_update_check.complete) return;
        info = std::move(g_update_check.info);
        manual = g_update_check.manual;
        g_update_check.complete = false;
    }
    if (!info || (!manual && !g_ui.update_check_enabled) || info->version == g_ui.update_ignored_version) return;
    g_ui.update_version = info->version;
    g_ui.update_sha256 = info->sha256;
    g_ui.update_release_url = info->release_url;
    g_ui.update_asset_url = info->asset_url;
    g_ui.update_ignore_checked = false;
    g_ui.update_installing = false;
    g_ui.update_progress = 0;
    g_ui.update_error.clear();
    g_ui.settings_open = false;
    g_ui.settings_target = false;
    g_ui.confirm_open = false;
    g_ui.confirm_index = -1;
    if (!g_ui.visible) show_panel();
    g_ui.update_dialog_open = true;
    set_target_height(wanted_panel_height());
    apply_layout();
}

void start_update_install() {
    if (g_ui.update_installing) return;
    UpdateInfo info;
    info.version = g_ui.update_version;
    info.sha256 = g_ui.update_sha256;
    info.release_url = g_ui.update_release_url;
    info.asset_url = g_ui.update_asset_url;
    {
        std::lock_guard<std::mutex> lock(g_update_install.mutex);
        if (g_update_install.in_flight) return;
        g_update_install.in_flight = true;
        g_update_install.complete = false;
        g_update_install.progress = 0;
        g_update_install.staged.clear();
        g_update_install.error.clear();
    }
    g_ui.update_installing = true;
    g_ui.update_progress = 0;
    g_ui.update_error.clear();
    set_target_height(wanted_panel_height());
    apply_layout();
    std::thread([info] {
        try {
            std::filesystem::path staged = download_update(info, [](double progress) {
                std::lock_guard<std::mutex> lock(g_update_install.mutex);
                g_update_install.progress = std::clamp(progress, 0.0, 1.0);
            });
            std::lock_guard<std::mutex> lock(g_update_install.mutex);
            g_update_install.staged = std::move(staged);
            g_update_install.complete = true;
            g_update_install.in_flight = false;
        } catch (const std::exception& error) {
            diagnostics_log("update install error=" + std::string(error.what()));
            std::lock_guard<std::mutex> lock(g_update_install.mutex);
            g_update_install.error = error.what();
            g_update_install.complete = true;
            g_update_install.in_flight = false;
        }
    }).detach();
}

void poll_update_install_result() {
    std::filesystem::path staged;
    std::string error;
    {
        std::lock_guard<std::mutex> lock(g_update_install.mutex);
        g_ui.update_progress = std::clamp(g_update_install.progress, 0.0, 1.0);
        if (!g_update_install.complete) return;
        staged = std::move(g_update_install.staged);
        error = std::move(g_update_install.error);
        g_update_install.complete = false;
    }
    if (!error.empty()) {
        g_ui.update_installing = false;
        g_ui.update_error = error;
        set_target_height(wanted_panel_height());
        apply_layout();
        return;
    }
    if (staged.empty() || !launch_update_helper(staged, current_executable_path(), g_ui.update_sha256)) {
        g_ui.update_installing = false;
        g_ui.update_error = "Unable to start update helper";
        std::error_code cleanup_error;
        std::filesystem::remove(staged, cleanup_error);
        set_target_height(wanted_panel_height());
        apply_layout();
        return;
    }
    g_ui.update_dialog_open = false;
    g_ui.update_installing = false;
    g_ui.visible = false;
    SDL_HideWindow(g_ui.window);
    g_quit = true;
}

void finish_update_dialog(bool install) {
    if (g_ui.update_ignore_checked) g_ui.update_ignored_version = g_ui.update_version;
    if (!g_ui.update_ignored_version.empty()) save_layout();
    if (install) {
        start_update_install();
        return;
    }
    g_ui.update_dialog_open = false;
    g_ui.update_ignore_checked = false;
    g_ui.update_error.clear();
    g_ui.update_progress = 0;
    set_target_height(wanted_panel_height());
    apply_layout();
}

void logout_provider(int index) {
    clear_credentials_provider(store_key(index));
    std::lock_guard<std::mutex> lock(g_app.mutex);
    auto& state = g_app.providers[index];
    ++state.operation_id;
    state.busy = false;
    state.logged_in = false;
    state.account.clear();
    state.account_label.clear();
    state.status = "Logged out";
    state.primary_used = 0;
    state.secondary_used = 0;
    state.tertiary_used = 0;
    state.primary_reset = 0;
    state.secondary_reset = 0;
    state.tertiary_reset = 0;
    state.tertiary_shown = false;
    state.reset_refresh_attempted_at = 0;
    state.last_refresh_ms = 0;
    if (index >= kKindCount) {
        g_app.slot_kind[index] = -1;
        g_app.enabled[index] = false;
    }
}

void remove_provider_slot(int index) {
    if (index < 0 || index >= kProviderCount || kind_of(index) < 0) return;
    if (index >= kKindCount) logout_provider(index);
    else {
        g_app.listed[kind_of(index)] = false;
        g_app.enabled[index] = false;
        g_ui.model_open[index] = false;
    }
    g_ui.meter_pinned[index] = false;
    g_ui.meter_returning[index] = false;
    g_ui.meter_drop_hover[index] = false;
    g_ui.dock_drop_anim[index] = 0.0f;
    g_ui.meter_card_open[index] = false;
    g_ui.meter_anim[index] = 0;
    g_ui.meter_screen_x[index] = 0;
    g_ui.meter_screen_y[index] = 0;
    g_ui.confirm_open = false;
    g_ui.confirm_index = -1;
    save_layout();
    sync_callout_open();
    apply_layout();
}

int alloc_slot(int kind, int acct = -1) {
    if (kind < 0 || kind >= kKindCount) return -1;
    {
        std::lock_guard<std::mutex> lock(g_app.mutex);
        if (acct < 0) {
            acct = 1;
            for (int i = 0; i < kMaxSlots; ++i) if (g_app.slot_kind[i] == kind) acct = std::max(acct, g_app.slot_acct[i] + 1);
        }
        for (int i = kKindCount; i < kMaxSlots; ++i) {
            if (g_app.slot_kind[i] >= 0) continue;
            g_app.slot_kind[i] = kind;
            g_app.slot_acct[i] = acct;
            g_app.enabled[i] = true;
            g_app.selected = i;
            auto& state = g_app.providers[i];
            state = ProviderState{};
            state.primary_row = primary_row_label(i);
            state.secondary_row = secondary_row_label(i);
            state.secondary_available = kind_of(i) != 4;
            return i;
        }
    }
    return -1;
}

void toggle_model_pin(int index) {
    if (g_ui.meter_card_open[index]) {
        float scale = std::max(0.01f, g_ui.panel_scale);
        g_ui.model_off_x[index] = (static_cast<float>(g_ui.meter_card_screen_x[index]) - static_cast<float>(g_ui.dock_anchor_x)) / scale;
        g_ui.model_off_y[index] = (static_cast<float>(g_ui.meter_card_screen_y[index]) - static_cast<float>(g_ui.dock_anchor_y)) / scale;
        g_ui.meter_card_open[index] = false;
        g_ui.meter_pinned[index] = false;
    }
    g_ui.model_open[index] = true;
    g_ui.card_raise_pending[index] = true;
    g_ui.model_pinned[index] = !g_ui.model_pinned[index];
    if (g_ui.model_pinned[index]) {
        g_ui.model_detached[index] = true;
        g_ui.model_off_x[index] = callout_x_for(index) - g_ui.dock_ox;
        g_ui.model_off_y[index] = callout_y_for(index) - g_ui.dock_oy;
    } else {
        for (int j = 0; j < kProviderCount; ++j) {
            if (j != index && model_is_snapped(j)) g_ui.model_open[j] = false;
        }
        g_ui.model_detached[index] = false;
        g_ui.model_off_x[index] = snap_off_x();
        g_ui.model_off_y[index] = snap_off_y(index);
    }
    sync_callout_open();
    apply_layout();
}

void toggle_model_callout(int index) {
    {
        std::lock_guard<std::mutex> lock(g_app.mutex);
        g_app.selected = index;
    }
    g_ui.settings_open = false;
    g_ui.settings_target = false;
    g_ui.settings_anim = 0;
    if (g_ui.model_open[index]) {
        g_ui.model_open[index] = false;
        g_ui.model_pinned[index] = false;
        g_ui.model_detached[index] = false;
        sync_callout_open();
        apply_layout();
        return;
    }
    for (int j = 0; j < kProviderCount; ++j) {
        if (j != index && model_is_snapped(j)) g_ui.model_open[j] = false;
    }
    g_ui.model_open[index] = true;
    g_ui.card_raise_pending[index] = true;
    g_ui.model_detached[index] = false;
    g_ui.model_off_x[index] = snap_off_x();
    g_ui.model_off_y[index] = snap_off_y(index);
    g_ui.callout_open = true;
    apply_layout();
}

void copy_login_link(int index) {
    try {
        OAuthLoginSession session = oauth_prepare_login_provider(store_key(index));
        if (!SDL_SetClipboardText(session.authorize_url.c_str())) {
            diagnostics_log(std::string("oauth link copy failed provider=") + provider_key(index) + " error=" + SDL_GetError());
            return;
        }
        diagnostics_log(std::string("oauth link copied provider=") + provider_key(index));
    } catch (const std::exception& error) {
        diagnostics_log(std::string("oauth link copy failed provider=") + provider_key(index) + " error=" + error.what());
    }
}

void handle_right_click(float x, float y) {
    if (g_ui.settings_open) {
        for (int i = 0; i < kProviderCount; ++i) if (contains(g_ui.settings_action[i], x, y)) {
            copy_login_link(i);
            return;
        }
    }
    for (int i = 0; i < kProviderCount; ++i) if (contains(g_ui.model_warm_button[i], x, y)) {
        open_warm_menu(g_ui.window, i);
        return;
    }
    request_settings(!g_ui.settings_target);
    apply_layout();
}

void handle_click(float x, float y) {
    if (g_ui.update_dialog_open) {
        if (contains(g_ui.update_ignore, x, y)) g_ui.update_ignore_checked = !g_ui.update_ignore_checked;
        else if (contains(g_ui.update_yes, x, y)) finish_update_dialog(true);
        else if (contains(g_ui.update_later, x, y)) finish_update_dialog(false);
        return;
    }
    if (g_ui.confirm_open) {
        if (contains(g_ui.confirm_delete, x, y)) remove_provider_slot(g_ui.confirm_index);
        else if (contains(g_ui.confirm_cancel, x, y)) { g_ui.confirm_open = false; g_ui.confirm_index = -1; }
        return;
    }
    for (int i = 0; i < kProviderCount; ++i) {
        if (contains(g_ui.model_warm_button[i], x, y)) { warm_async_for(i); return; }
        if (!contains(g_ui.model_pin_button[i], x, y)) continue;
        toggle_model_pin(i);
        return;
    }
    if (contains(g_ui.callout_pin_button, x, y)) {
        toggle_model_pin(selected_provider());
        return;
    }
    if (g_ui.pin_hovered) {
        g_ui.pinned = !g_ui.pinned;
        return;
    }
    if (g_ui.gear_hovered) {
        request_settings(!g_ui.settings_target);
        apply_layout();
        return;
    }
    int ring = ring_index_at(x, y);
    if (ring >= 0 && !g_ui.api_key_mode && !g_ui.oauth_code_mode) {
        int i = ring;
        request_settings(false);
        toggle_model_callout(i);
        if (provider_has_auth(i)) refresh_usage_async_for(i, false);
        return;
    }
    if (g_ui.api_key_mode) {
        if (contains(g_ui.api_input, x, y)) {
            g_ui.api_input_focused = true;
            SDL_StartTextInput(g_ui.window);
        } else if (contains(g_ui.api_ok, x, y)) save_api_key();
        else if (contains(g_ui.api_browser, x, y)) start_opencode_device_login();
        else if (contains(g_ui.api_cancel, x, y)) {
            g_ui.api_key_mode = false;
            g_ui.api_input_focused = false;
            set_target_height(wanted_panel_height());
            SDL_StopTextInput(g_ui.window);
        }
        return;
    }
    if (g_ui.oauth_code_mode) {
        if (contains(g_ui.oauth_code_input_box, x, y)) {
            g_ui.oauth_code_input_focused = true;
            SDL_StartTextInput(g_ui.window);
        } else if (contains(g_ui.oauth_code_ok, x, y)) save_oauth_code();
        else if (contains(g_ui.oauth_code_cancel, x, y)) cancel_oauth_code_login();
        return;
    }
    if (contains(g_ui.pin_button, x, y)) {
        g_ui.pinned = !g_ui.pinned;
        return;
    }
    if (contains(g_ui.gear_button, x, y)) {
        request_settings(!g_ui.settings_target);
        apply_layout();
        return;
    }
    if (g_ui.settings_open) {
        if (contains(g_ui.settings_models_tab, x, y)) {
            if (g_ui.settings_tab != 0) { g_ui.settings_tab = 0; save_layout(); set_target_height(wanted_panel_height()); apply_layout(); }
            return;
        }
        if (contains(g_ui.settings_preferences_tab, x, y)) {
            if (g_ui.settings_tab != 1) { g_ui.settings_tab = 1; save_layout(); set_target_height(wanted_panel_height()); apply_layout(); }
            return;
        }
        if (contains(g_ui.settings_animation_toggle, x, y)) {
            g_ui.animations_enabled = !g_ui.animations_enabled;
            if (!g_ui.animations_enabled) g_ui.ring_time = 0;
            save_layout();
            return;
        }
        if (contains(g_ui.settings_tray_icon_mode, x, y)) {
            g_ui.tray_icon_light = !g_ui.tray_icon_light;
            if (g_ui.tray_icon_style_entry) SDL_SetTrayEntryChecked(g_ui.tray_icon_style_entry, g_ui.tray_icon_light);
            save_layout();
            sync_tray_icon();
            return;
        }
        if (contains(g_ui.settings_fill_toggle, x, y)) {
            g_ui.show_remaining = !g_ui.show_remaining;
            save_layout();
            return;
        }
        if (contains(g_ui.settings_refresh_prev, x, y)) {
            g_ui.refresh_interval_seconds = previous_refresh_interval(g_ui.refresh_interval_seconds);
            save_layout();
            return;
        }
        if (contains(g_ui.settings_refresh_next, x, y)) {
            g_ui.refresh_interval_seconds = next_refresh_interval(g_ui.refresh_interval_seconds);
            save_layout();
            return;
        }
        if (contains(g_ui.settings_refresh_interval, x, y)) {
            g_ui.refresh_interval_seconds = next_refresh_interval(g_ui.refresh_interval_seconds);
            save_layout();
            return;
        }
        if (contains(g_ui.settings_scale_prev, x, y)) {
            g_ui.ui_scale = previous_ui_scale(g_ui.ui_scale);
            save_layout();
            apply_ui_scale();
            return;
        }
        if (contains(g_ui.settings_scale_next, x, y)) {
            g_ui.ui_scale = next_ui_scale(g_ui.ui_scale);
            save_layout();
            apply_ui_scale();
            return;
        }
        if (contains(g_ui.settings_scale, x, y)) {
            g_ui.ui_scale = next_ui_scale(g_ui.ui_scale);
            save_layout();
            apply_ui_scale();
            return;
        }
        if (contains(g_ui.settings_time_prev, x, y) || contains(g_ui.settings_time_next, x, y)) {
            g_ui.use_24_hour = !g_ui.use_24_hour;
            save_layout();
            return;
        }
        if (contains(g_ui.settings_time_format, x, y)) {
            g_ui.use_24_hour = !g_ui.use_24_hour;
            save_layout();
            return;
        }
        if (contains(g_ui.settings_window_prev, x, y) || contains(g_ui.settings_window_next, x, y)) {
            g_ui.always_on_top = !g_ui.always_on_top;
            apply_window_mode();
            save_layout();
            return;
        }
        if (contains(g_ui.settings_window_mode, x, y)) {
            g_ui.always_on_top = !g_ui.always_on_top;
            apply_window_mode();
            save_layout();
            return;
        }
        if (contains(g_ui.settings_update_toggle, x, y)) {
            g_ui.update_check_enabled = !g_ui.update_check_enabled;
            save_layout();
            return;
        }
        if (contains(g_ui.settings_check_updates, x, y)) {
            start_update_check(true);
            return;
        }
        for (int k = 0; k < kKindCount; ++k) {
            if (contains(g_ui.settings_add_kind[k], x, y)) {
                g_app.listed[k] = true;
                g_app.enabled[k] = true;
                save_layout();
                apply_layout();
                return;
            }
            if (!contains(g_ui.settings_add[k], x, y)) continue;
            int slot = alloc_slot(k);
            if (slot < 0) return;
            save_layout();
            apply_layout();
            login_async_for(slot);
            return;
        }
        for (int i = 0; i < kProviderCount; ++i) {
            if (!contains(g_ui.settings_remove[i], x, y)) continue;
            g_ui.confirm_open = true;
            g_ui.confirm_index = i;
            return;
        }
        for (int i = 0; i < kProviderCount; ++i) {
            if (!contains(g_ui.settings_star[i], x, y)) continue;
            g_ui.tray_main_model = g_ui.tray_main_model == i ? -1 : i;
            save_layout();
            sync_tray_icon();
            return;
        }
        for (int i = 0; i < kProviderCount; ++i) {
            if (contains(g_ui.settings_toggle[i], x, y)) {
                {
                    std::lock_guard<std::mutex> lock(g_app.mutex);
                    bool others = false;
                    for (int j = 0; j < kProviderCount; ++j) if (j != i && g_app.enabled[j]) others = true;
                    if (g_app.enabled[i] && !others) return;
                    g_app.enabled[i] = !g_app.enabled[i];
                    if (g_app.enabled[i]) g_app.selected = i;
                    else if (g_app.selected == i) {
                        for (int j = 0; j < kProviderCount; ++j) if (g_app.enabled[j]) { g_app.selected = j; break; }
                    }
                }
                save_layout();
                set_target_height(wanted_panel_height());
                return;
            }
            if (contains(g_ui.settings_action[i], x, y)) {
                bool logged_in = false;
                {
                    std::lock_guard<std::mutex> lock(g_app.mutex);
                    logged_in = g_app.providers[i].logged_in;
                    g_app.selected = i;
                }
                if (logged_in) logout_provider(i);
                else login_async_for(i);
                return;
            }
        }
        if (contains(g_ui.settings_refresh, x, y)) {
            for (int i = 0; i < kProviderCount; ++i) if (provider_has_auth(i)) refresh_usage_async_for(i, true);
            return;
        }
        if (contains(g_ui.settings_quit, x, y)) {
            g_quit = true;
            return;
        }
        return;
    }
    for (int i = 0; i < kProviderCount; ++i) {
        if (!contains(g_ui.ring_slots[i], x, y)) continue;
        toggle_model_callout(i);
        if (provider_has_auth(i)) refresh_usage_async_for(i, false);
        set_target_height(wanted_panel_height());
        return;
    }
}

void handle_mouse_down(float x, float y) {
    g_ui.click_armed = false;
    g_ui.dragging_model = -1;
    g_ui.drag_layout_ready = false;
    g_ui.reorder_slot = -1;
    g_ui.pending_ring = -1;
    if (g_ui.confirm_open) {
        if (over_click_target(x, y)) handle_click(x, y);
        g_ui.click_armed = true;
        return;
    }
    if (g_ui.update_dialog_open) {
        if (over_click_target(x, y)) handle_click(x, y);
        else if (!g_ui.update_installing) finish_update_dialog(false);
        g_ui.click_armed = true;
        return;
    }
    int ring = ring_index_at(x, y);
    if (ring >= 0 && !g_ui.api_key_mode && !g_ui.oauth_code_mode) {
        g_ui.hover_ring = ring;
        if (g_ui.settings_open) {
            handle_click(x, y);
            g_ui.click_armed = true;
            return;
        }
        g_ui.pending_ring = g_ui.hover_ring;
        g_ui.press_x = x;
        g_ui.press_y = y;
        SDL_CaptureMouse(true);
        return;
    }
    if (g_ui.gear_hovered || g_ui.pin_hovered || over_click_target(x, y)) {
        handle_click(x, y);
        g_ui.click_armed = true;
        return;
    }
    for (int i = kProviderCount - 1; i >= 0; --i) {
        if (!g_ui.model_open[i] || !contains(g_ui.model_callout_rect[i], x, y)) continue;
        if (contains(g_ui.model_pin_button[i], x, y)) continue;
        g_ui.dragging_model = i;
        g_ui.grab_x = static_cast<int>(x - g_ui.model_callout_rect[i].x);
        g_ui.grab_y = static_cast<int>(y - g_ui.model_callout_rect[i].y);
        g_ui.model_off_x[i] = g_ui.model_callout_rect[i].x - g_ui.dock_ox;
        g_ui.model_off_y[i] = g_ui.model_callout_rect[i].y - g_ui.dock_oy;
        begin_card_drag(i);
        return;
    }
    if (!contains(g_ui.dock_rect, x, y) && !left_sheet_open()) {
        hide_panel();
        return;
    }
    int wx = 0;
    int wy = 0;
    float gx = 0;
    float gy = 0;
    SDL_GetWindowPosition(g_ui.window, &wx, &wy);
    SDL_GetGlobalMouseState(&gx, &gy);
    capture_pinned_card_positions();
    g_ui.dragging = true;
    g_ui.drag_moved = false;
    g_ui.drag_offset_x = static_cast<int>(gx) - wx;
    g_ui.drag_offset_y = static_cast<int>(gy) - wy;
    SDL_CaptureMouse(true);
}

void handle_mouse_motion() {
    float gx = 0, gy = 0, lx = 0, ly = 0;
    SDL_GetGlobalMouseState(&gx, &gy);
    int wx = 0, wy = 0;
    SDL_GetWindowPosition(g_ui.window, &wx, &wy);
    window_to_logical(gx - static_cast<float>(wx), gy - static_cast<float>(wy), &lx, &ly);
    if (g_ui.pending_ring >= 0 || g_ui.reorder_slot >= 0) {
        float dx = lx - g_ui.press_x;
        float dy = ly - g_ui.press_y;
        bool near_dock = lx >= g_ui.dock_rect.x - 12.0f && lx <= g_ui.dock_rect.x + g_ui.dock_rect.w + 12.0f && ly >= g_ui.dock_rect.y - 12.0f && ly <= g_ui.dock_rect.y + g_ui.dock_rect.h + 12.0f;
        if (!near_dock && dx * dx + dy * dy > 576.0f) {
            int index = g_ui.reorder_slot >= 0 ? g_ui.reorder_slot : g_ui.pending_ring;
            g_ui.pending_ring = -1;
            g_ui.reorder_slot = -1;
            g_ui.reorder_anim[index] = 0;
            {
                std::lock_guard<std::mutex> lock(g_app.mutex);
                g_app.selected = index;
            }
            for (int j = 0; j < kProviderCount; ++j) if (j != index && model_is_snapped(j)) g_ui.model_open[j] = false;
            float scale = std::max(0.01f, g_ui.panel_scale);
            g_ui.model_open[index] = false;
            g_ui.model_pinned[index] = false;
            g_ui.model_detached[index] = false;
            g_ui.meter_pinned[index] = true;
            g_ui.meter_press_x = gx;
            g_ui.meter_press_y = gy;
            g_ui.grab_x = kMeterWindowWidth / 2;
            g_ui.grab_y = kMeterWindowHeight / 2;
            g_ui.meter_screen_x[index] = static_cast<int>(std::lround(gx - static_cast<float>(g_ui.grab_x) * scale));
            g_ui.meter_screen_y[index] = static_cast<int>(std::lround(gy - static_cast<float>(g_ui.grab_y) * scale));
            g_ui.drag_moved = true;
            g_ui.dragging_meter_card = false;
            sync_callout_open();
            g_ui.dragging_model = index;
            g_ui.drag_layout_ready = true;
            if (provider_has_auth(index)) refresh_usage_async_for(index, false);
            sync_card_windows();
            return;
        }
        if (g_ui.reorder_slot >= 0 || (g_ui.pending_ring >= 0 && near_dock && std::abs(dy) > 10.0f && std::abs(dy) >= std::abs(dx))) {
            int index = g_ui.reorder_slot >= 0 ? g_ui.reorder_slot : g_ui.pending_ring;
            g_ui.pending_ring = -1;
            g_ui.reorder_slot = index;
            g_ui.reorder_anim[index] = 1.0f;
            int over = slot_at_dock_y(ly);
            if (over >= 0 && over != index) {
                swap_dock_order(index, over);
                save_layout();
            }
            return;
        }
        return;
    }
    if (g_ui.dragging_model >= 0) {
        int index = g_ui.dragging_model;
        float scale = std::max(0.01f, g_ui.panel_scale);
        if (g_ui.dragging_meter_card) {
            float move_x = gx - g_ui.meter_press_x;
            float move_y = gy - g_ui.meter_press_y;
            if (move_x * move_x + move_y * move_y > 36.0f * scale * scale) g_ui.drag_moved = true;
            g_ui.meter_card_screen_x[index] = static_cast<int>(std::lround(gx - static_cast<float>(g_ui.grab_x) * scale));
            g_ui.meter_card_screen_y[index] = static_cast<int>(std::lround(gy - static_cast<float>(g_ui.grab_y) * scale));
            sync_card_windows();
            return;
        }
        if (g_ui.meter_pinned[index] && !g_ui.dragging_meter_card) {
            float move_x = gx - g_ui.meter_press_x;
            float move_y = gy - g_ui.meter_press_y;
            if (move_x * move_x + move_y * move_y > 36.0f * scale * scale) g_ui.drag_moved = true;
            g_ui.meter_drop_hover[index] = global_point_in_dock(gx, gy);
            g_ui.meter_screen_x[index] = static_cast<int>(std::lround(gx - static_cast<float>(g_ui.grab_x) * scale));
            g_ui.meter_screen_y[index] = static_cast<int>(std::lround(gy - static_cast<float>(g_ui.grab_y) * scale));
            if (g_ui.meter_drop_hover[index]) {
                insert_meter_at_dock_y(index, ly);
                float target_x = static_cast<float>(g_ui.dock_anchor_x) + (kDockWidth - kMeterWindowWidth) * scale * 0.5f;
                g_ui.meter_screen_x[index] += static_cast<int>(std::lround(std::clamp(target_x - g_ui.meter_screen_x[index], -8.0f * scale, 8.0f * scale) * 0.25f));
            }
            sync_card_windows();
            return;
        }
        g_ui.model_off_x[index] = (gx - static_cast<float>(g_ui.grab_x) * scale - static_cast<float>(g_ui.dock_anchor_x)) / scale;
        g_ui.model_off_y[index] = (gy - static_cast<float>(g_ui.grab_y) * scale - static_cast<float>(g_ui.dock_anchor_y)) / scale;
        float dx = g_ui.model_off_x[index] - snap_off_x();
        float dy = g_ui.model_off_y[index] - snap_off_y(index);
        if (dx * dx + dy * dy > 400.0f) g_ui.model_detached[index] = true;
        if (g_ui.card_window[index]) sync_card_windows();
        return;
    }
    if (!g_ui.dragging) return;
    int nx = static_cast<int>(gx) - g_ui.drag_offset_x;
    int ny = static_cast<int>(gy) - g_ui.drag_offset_y;
    SDL_Rect usable{};
    if (usable_bounds_for_point(static_cast<int>(std::round(gx)), static_cast<int>(std::round(gy)), &usable)) clamp_window_to_usable(usable, panel_width_px(), panel_height_px(), &nx, &ny);
    SDL_SetWindowPosition(g_ui.window, nx, ny);
    SDL_SyncWindow(g_ui.window);
    g_ui.anchor_bottom = ny + panel_height_px();
    capture_dock_anchor();
    preserve_pinned_card_positions();
    sync_card_windows();
    g_ui.drag_moved = true;
}

void handle_mouse_up(float x, float y) {
    SDL_CaptureMouse(false);
    if (g_ui.reorder_slot >= 0) {
        int index = g_ui.reorder_slot;
        g_ui.reorder_anim[index] = 1.0f;
        g_ui.reorder_slot = -1;
        g_ui.pending_ring = -1;
        apply_layout();
        return;
    }
    if (g_ui.pending_ring >= 0) {
        int index = g_ui.pending_ring;
        g_ui.pending_ring = -1;
        toggle_model_callout(index);
        if (provider_has_auth(index)) refresh_usage_async_for(index, false);
        return;
    }
    if (g_ui.click_armed) {
        g_ui.click_armed = false;
        g_ui.dragging = false;
        g_ui.preserving_pinned_cards = false;
        g_ui.drag_layout_ready = false;
        g_ui.drag_moved = false;
        return;
    }
    if (g_ui.dragging_model >= 0) {
        end_card_drag(g_ui.dragging_model);
        return;
    }
    bool was_dragging = g_ui.dragging;
    bool moved = g_ui.drag_moved;
    g_ui.dragging = false;
    g_ui.preserving_pinned_cards = false;
    g_ui.drag_moved = false;
    if (!was_dragging || !moved) handle_click(x, y);
}

void load_layout() {
    auto raw = credential_load_named("layout");
    if (!raw) return;
    if (auto remain = json_number(*raw, "remain")) g_ui.show_remaining = *remain != 0;
    if (auto refresh = json_number(*raw, "refresh_seconds")) {
        int value = static_cast<int>(*refresh);
        if (valid_refresh_interval(value)) g_ui.refresh_interval_seconds = value;
    } else if (auto refresh = json_number(*raw, "refresh")) {
        int value = static_cast<int>(*refresh) * 60;
        if (valid_refresh_interval(value)) g_ui.refresh_interval_seconds = value;
    }
    if (auto scale = json_number(*raw, "ui_scale")) {
        float value = static_cast<float>(*scale);
        if (valid_ui_scale(value)) g_ui.ui_scale = value;
    }
    if (auto time = json_number(*raw, "time_24h")) g_ui.use_24_hour = *time != 0;
    if (auto top = json_number(*raw, "always_on_top")) g_ui.always_on_top = *top != 0;
    if (auto main = json_number(*raw, "tray_main")) {
        int value = static_cast<int>(*main);
        if (value >= 0 && value < kProviderCount) g_ui.tray_main_model = value;
    }
    if (auto light = json_number(*raw, "tray_light")) g_ui.tray_icon_light = *light != 0;
    if (auto tab = json_number(*raw, "settings_tab")) g_ui.settings_tab = static_cast<int>(*tab) == 1 ? 1 : 0;
    if (auto animations = json_number(*raw, "animations")) g_ui.animations_enabled = *animations != 0;
    if (auto updates = json_number(*raw, "update_check")) g_ui.update_check_enabled = *updates != 0;
    g_ui.update_ignored_version = json_string(*raw, "update_ignored").value_or("");
    std::lock_guard<std::mutex> lock(g_app.mutex);
    for (int i = 0; i < kKindCount; ++i) {
        if (auto flag = json_number(*raw, "l" + std::to_string(i))) g_app.listed[i] = *flag != 0;
    }
    if (auto selected = json_number(*raw, "selected")) {
        int value = static_cast<int>(*selected);
        if (value >= 0 && value < kProviderCount) g_app.selected = value;
    }
    bool any = false;
    for (int i = 0; i < kProviderCount; ++i) {
        if (auto flag = json_number(*raw, "e" + std::to_string(i))) {
            g_app.enabled[i] = *flag != 0;
            any = true;
        }
        if (auto order = json_number(*raw, "o" + std::to_string(i))) {
            int value = static_cast<int>(*order);
            if (value >= 0 && value < kProviderCount) g_app.dock_order[i] = value;
        }
        if (auto warm_auto = json_number(*raw, "wa" + std::to_string(i))) g_app.providers[i].warm_auto = *warm_auto != 0;
        if (i >= kKindCount) {
            if (auto kind = json_number(*raw, "sk" + std::to_string(i))) g_app.slot_kind[i] = static_cast<int>(*kind);
            if (auto acct = json_number(*raw, "sa" + std::to_string(i))) g_app.slot_acct[i] = static_cast<int>(*acct);
        }
    }
    if (auto kind5 = json_number(*raw, "sk5"); kind5 && *kind5 != 5) g_app.enabled[5] = false;
    if (!any) {
        for (int i = 0; i < 3; ++i) {
            std::string key = "tab" + std::to_string(i);
            auto value = json_number(*raw, key);
            if (value && *value >= 0 && *value < kProviderCount) g_app.enabled[static_cast<int>(*value)] = true;
        }
    }
}

void init_state() {
    load_layout();
    for (int kind = 0; kind < kKindCount; ++kind) {
        for (int acct = 1; acct <= 4; ++acct) {
            std::string store = std::string(kind_key(kind)) + "_" + std::to_string(acct);
            bool has = kind == 2 || kind == 5 ? load_api_key_provider(store).has_value() || load_credentials_provider(store).has_value() : load_credentials_provider(store).has_value();
            if (!has) continue;
            bool exists = false;
            for (int i = 0; i < kMaxSlots; ++i) if (kind_of(i) == kind && acct_of(i) == acct) exists = true;
            if (!exists) alloc_slot(kind, acct);
        }
    }
    std::lock_guard<std::mutex> lock(g_app.mutex);
    for (int i = 0; i < kProviderCount; ++i) {
        if (kind_of(i) < 0) continue;
        auto& state = g_app.providers[i];
        state.logged_in = provider_has_auth(i);
        state.status = state.logged_in ? "Ready to refresh " + std::string(provider_label(i)) : "Not logged in";
        state.primary_row = primary_row_label(i);
        state.secondary_row = secondary_row_label(i);
        state.tertiary_row = tertiary_row_label(i);
        state.secondary_available = kind_of(i) != 4;
        if (kind_of(i) == 2) {
            state.status = state.logged_in ? "Ready to refresh GLM" : "No GLM API key saved";
            state.account = state.logged_in ? "GLM API key" : "";
            state.account_label = state.logged_in ? "GLM" : "";
        } else if (kind_of(i) == 5) {
            state.status = state.logged_in ? "Ready to refresh OpenCode Go" : "No OpenCode Go credentials saved";
            state.account = state.logged_in ? "OpenCode Go" : "";
            state.account_label = state.logged_in ? "Go" : "";
        } else if (state.logged_in) {
            state.account = provider_label(i);
            state.account_label = provider_label(i);
        }
    }
    if (kind_of(g_app.selected) < 0 || !g_app.enabled[g_app.selected]) {
        for (int i = 0; i < kProviderCount; ++i) if (kind_of(i) >= 0 && g_app.enabled[i]) { g_app.selected = i; break; }
    }
}

std::optional<std::filesystem::path> first_existing_font(const std::vector<std::filesystem::path>& paths) {
    for (const auto& path : paths) {
        std::error_code error;
        if (std::filesystem::exists(path, error)) return path;
    }
    return std::nullopt;
}

bool init_fonts() {
    auto regular = first_existing_font({
        "C:/Windows/Fonts/segoeui.ttf",
        "/System/Library/Fonts/SFNS.ttf",
        "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf"
    });
    auto bold = first_existing_font({
        "C:/Windows/Fonts/segoeuib.ttf",
        "/System/Library/Fonts/SFNS.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/liberation2/LiberationSans-Bold.ttf"
    });
    if (!regular) return false;
    g_ui.font_path = *regular;
    g_ui.font_bold_path = bold ? *bold : *regular;
    return load_fonts_for_scale(g_ui.render_scale);
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--apply-update") return apply_update_helper(argc, argv);
    bool debug = false;
    for (int i = 1; i < argc; ++i) if (std::string(argv[i]) == "--debug") debug = true;
    diagnostics_init(debug);
    SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
#if defined(_WIN32)
    SDL_SetHint(SDL_HINT_WINDOWS_ERASE_BACKGROUND_MODE, "never");
    SDL_SetHint("SDL_WINDOW_RETAIN_CONTENT", "1");
#endif
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        return 1;
    }
    if (!TTF_Init()) {
        SDL_Quit();
        return 1;
    }
    SDL_SetAppMetadata("LLM Usage Tray", LLM_USAGE_TRAY_VERSION, "works.tward.llm-usage-tray");

    g_ui.window = SDL_CreateWindow("LLM Usage Tray", kPanelWidth, 280,
        SDL_WINDOW_HIDDEN | SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALWAYS_ON_TOP |
        SDL_WINDOW_TRANSPARENT | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!g_ui.window) return 1;
#if defined(__linux__)
    SDL_SetWindowHitTest(g_ui.window, hit_test, nullptr);
#endif
    g_ui.renderer = SDL_CreateRenderer(g_ui.window, nullptr);
    if (!g_ui.renderer) return 1;
    init_state();
    apply_window_mode();
    g_ui.premul = SDL_ComposeCustomBlendMode(
        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
    g_ui.panel_scale = window_panel_scale();
    SDL_SetWindowSize(g_ui.window, panel_width_px(), panel_height_px());
    SDL_SyncWindow(g_ui.window);
    SDL_SetRenderVSync(g_ui.renderer, 1);
    SDL_SetRenderDrawBlendMode(g_ui.renderer, SDL_BLENDMODE_BLEND);
    polish_native_window();
    update_render_metrics(false);
    if (!init_fonts()) return 1;
    icons_load(g_ui.renderer);

    create_tray();
    sync_tray_icon();
    if (g_ui.update_check_enabled) start_update_check(false);
    for (int i = 0; i < kProviderCount; ++i) {
        if (provider_has_auth(i)) refresh_usage_async_for(i, true);
    }

    long long last_poll = now_ms();
    long long last_expiry_poll = last_poll;
    long long last_tick = now_ms();
    while (!g_quit) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            float ex = 0, ey = 0;
            SDL_WindowID event_window = 0;
            if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) event_window = event.button.windowID;
            else if (event.type == SDL_EVENT_MOUSE_MOTION) event_window = event.motion.windowID;
            else if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST || event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) event_window = event.window.windowID;
            int meter_card_index = meter_card_index_for_window(event_window);
            if (meter_card_index >= 0) {
                if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT) {
                    card_event_logical(meter_card_index, event, &ex, &ey, g_ui.meter_card_renderer[meter_card_index]);
                    handle_meter_card_mouse_down(meter_card_index, ex, ey);
                } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_RIGHT) {
                    card_event_logical(meter_card_index, event, &ex, &ey, g_ui.meter_card_renderer[meter_card_index]);
                    if (contains(g_ui.card_warm_button[meter_card_index], ex, ey)) open_warm_menu(g_ui.meter_card_window[meter_card_index], meter_card_index);
                } else if (event.type == SDL_EVENT_MOUSE_MOTION) {
                    handle_mouse_motion();
                } else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT) {
                    handle_meter_card_mouse_up(meter_card_index);
                }
                continue;
            }
            int card_index = card_index_for_window(event_window);
            if (card_index >= 0) {
                if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT) {
                    card_event_logical(card_index, event, &ex, &ey);
                    handle_card_mouse_down(card_index, ex, ey);
                } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_RIGHT) {
                    card_event_logical(card_index, event, &ex, &ey);
                    if (!g_ui.meter_pinned[card_index] && contains(g_ui.card_warm_button[card_index], ex, ey)) {
                        open_warm_menu(g_ui.card_window[card_index], card_index);
                    } else if (g_ui.meter_pinned[card_index]) {
                        begin_meter_return(card_index);
                        apply_layout();
                        sync_card_windows();
                    }
                } else if (event.type == SDL_EVENT_MOUSE_MOTION) {
                    handle_mouse_motion();
                } else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT) {
                    handle_card_mouse_up(card_index);
                }
                continue;
            }
            if (event.type == SDL_EVENT_QUIT) {
                if (g_ui.visible) hide_panel();
            }
            else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT) {
                event_logical(event, &ex, &ey);
                handle_mouse_down(ex, ey);
            } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_RIGHT) {
                event_logical(event, &ex, &ey);
                handle_right_click(ex, ey);
            } else if (event.type == SDL_EVENT_MOUSE_MOTION) {
                event_logical(event, &ex, &ey);
                handle_mouse_motion();
                if (g_ui.visible) update_hover(ex, ey);
            } else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT) {
                event_logical(event, &ex, &ey);
                handle_mouse_up(ex, ey);
            } else if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
#if defined(__linux__)
                if (!g_ui.dragging && g_ui.dragging_model < 0 && g_ui.reorder_slot < 0 && g_ui.pending_ring < 0 && now_ms() - g_ui.shown_at_ms > 250) hide_panel();
#endif
            }
            else if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
                update_render_metrics();
                update_window_shape();
            }
            else if (event.type == SDL_EVENT_TEXT_INPUT && g_ui.schedule_input) { g_ui.schedule_text += event.text.text; g_ui.schedule_error.clear(); }
            else if (event.type == SDL_EVENT_KEY_DOWN && g_ui.schedule_input) {
                bool paste = ((event.key.mod & SDL_KMOD_CTRL) && event.key.key == SDLK_V) || ((event.key.mod & SDL_KMOD_SHIFT) && event.key.key == SDLK_INSERT);
                if (event.key.key == SDLK_ESCAPE) close_schedule_input();
                else if (event.key.key == SDLK_RETURN || event.key.key == SDLK_KP_ENTER) { if (!g_ui.schedule_text.empty()) submit_schedule_input(); }
                else if (event.key.key == SDLK_BACKSPACE && !g_ui.schedule_text.empty()) g_ui.schedule_text.pop_back();
                else if (paste) { char* clip = SDL_GetClipboardText(); if (clip) { g_ui.schedule_text += trim_copy(clip); SDL_free(clip); } }
            }
            else if (event.type == SDL_EVENT_TEXT_INPUT && g_ui.api_key_mode && g_ui.api_input_focused) g_ui.api_key_input += event.text.text;
            else if (event.type == SDL_EVENT_TEXT_INPUT && g_ui.oauth_code_mode && g_ui.oauth_code_input_focused) g_ui.oauth_code_input += event.text.text;
            else if (event.type == SDL_EVENT_KEY_DOWN) {
                if (event.key.key == SDLK_ESCAPE && !g_ui.api_key_mode && !g_ui.oauth_code_mode) {
                    if (g_ui.settings_open || g_ui.callout_open) close_menus();
                    else hide_panel();
                } else if (g_ui.api_key_mode || g_ui.oauth_code_mode) {
                    bool oauth_code = g_ui.oauth_code_mode;
                    bool paste = ((event.key.mod & SDL_KMOD_CTRL) && event.key.key == SDLK_V) ||
                        ((event.key.mod & SDL_KMOD_SHIFT) && event.key.key == SDLK_INSERT);
                    if (paste) {
                        char* clip = SDL_GetClipboardText();
                        if (clip) {
                            std::string pasted = trim_copy(clip);
                            SDL_free(clip);
                            if (oauth_code) g_ui.oauth_code_input += compact_code(pasted);
                            else g_ui.api_key_input += pasted;
                            if (oauth_code) g_ui.oauth_code_input_focused = true;
                            else g_ui.api_input_focused = true;
                        }
                    } else if (event.key.key == SDLK_BACKSPACE && oauth_code && !g_ui.oauth_code_input.empty() && g_ui.oauth_code_input_focused) g_ui.oauth_code_input.pop_back();
                    else if (event.key.key == SDLK_BACKSPACE && !oauth_code && !g_ui.api_key_input.empty() && g_ui.api_input_focused) g_ui.api_key_input.pop_back();
                    else if (event.key.key == SDLK_RETURN || event.key.key == SDLK_KP_ENTER) {
                        if (oauth_code) save_oauth_code();
                        else save_api_key();
                    }
                    else if (event.key.key == SDLK_ESCAPE) {
                        if (oauth_code) cancel_oauth_code_login();
                        else {
                            g_ui.api_key_mode = false;
                            g_ui.api_input_focused = false;
                            set_target_height(wanted_panel_height());
                            SDL_StopTextInput(g_ui.window);
                        }
                    }
                }
            }
        }

        if (g_tray_toggle_requested.exchange(false)) toggle_panel_from_tray();
        else if (g_show_requested) show_panel();
        poll_update_check_result();
        poll_update_install_result();
        sync_tray_icon();
        if (g_refresh_requested.exchange(false)) refresh_usage_async_for(selected_provider(), true);
        if (g_warm_requested.exchange(false)) warm_async_for(selected_provider());
        tick_warm_schedules();
        if ((g_ui.pending_ring >= 0 || g_ui.reorder_slot >= 0) && !(SDL_GetGlobalMouseState(nullptr, nullptr) & SDL_BUTTON_LMASK)) handle_mouse_up(0, 0);
        if (g_ui.dragging_model >= 0 && !(SDL_GetGlobalMouseState(nullptr, nullptr) & SDL_BUTTON_LMASK)) {
            if (g_ui.dragging_meter_card) handle_meter_card_mouse_up(g_ui.dragging_model);
            else end_card_drag(g_ui.dragging_model);
        }
        sync_card_windows();

        if (g_ui.visible && !g_ui.dragging && g_ui.reorder_slot < 0 && g_ui.pending_ring < 0) {
            int wanted_height = wanted_panel_height();
            if (g_ui.target_height != wanted_height || g_ui.panel_height != g_ui.target_height) apply_layout();
        }

        if (now_ms() - last_poll > static_cast<long long>(g_ui.refresh_interval_seconds) * 1000) {
            last_poll = now_ms();
            for (int i = 0; i < kProviderCount; ++i) {
                if (provider_has_auth(i)) refresh_usage_async_for(i);
            }
        }
        long long expiry_now = now_ms();
        if (expiry_now - last_expiry_poll >= 1000) {
            last_expiry_poll = expiry_now;
            long long now_seconds = expiry_now / 1000;
            for (int i = 0; i < kProviderCount; ++i) {
                bool expired = false;
                {
                    std::lock_guard<std::mutex> lock(g_app.mutex);
                    const auto& state = g_app.providers[i];
                    long long reset = 0;
                    if (state.primary_reset > 0 && state.primary_reset <= now_seconds) reset = std::max(reset, state.primary_reset);
                    if (state.secondary_reset > 0 && state.secondary_reset <= now_seconds) reset = std::max(reset, state.secondary_reset);
                    expired = state.logged_in && !state.busy && reset > 0 && state.reset_refresh_attempted_at != reset;
                }
                if (expired) refresh_usage_async_for(i);
            }
        }

        long long tick_now = now_ms();
        float dt = std::clamp(static_cast<float>(tick_now - last_tick) / 1000.0f, 0.001f, 0.05f);
        last_tick = tick_now;
        bool cards_open = false;
        for (int i = 0; i < kProviderCount; ++i) if (g_ui.model_open[i] || g_ui.meter_pinned[i]) { cards_open = true; break; }
        if (g_ui.visible || cards_open) tick_ui(dt);
        raise_dragged_meter();
        poll_dismiss();
        if (g_ui.visible) {
            draw_panel();
        }
        if (g_ui.visible || cards_open) draw_card_windows();
        SDL_Delay(16);
    }

    destroy_card_windows();
    if (g_ui.tray) SDL_DestroyTray(g_ui.tray);
    if (g_ui.icon) SDL_DestroySurface(g_ui.icon);
    icons_unload();
    close_fonts();
    if (g_ui.renderer) SDL_DestroyRenderer(g_ui.renderer);
    if (g_ui.window) SDL_DestroyWindow(g_ui.window);
    TTF_Quit();
    SDL_Quit();
    return 0;
}
