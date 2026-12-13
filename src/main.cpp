// Kalz: calorie and nutrient tracker, touch UI built on SDL2 + SDL_ttf.
// Features: a food diary with calories, and a per-day nutrient view.
//
// The screen is laid out in a fixed 400 x 860 "logical" space and scaled to
// the device, so the same layout works on any phone.

#if __has_include(<SDL.h>)
#include <SDL.h>
#include <SDL_ttf.h>
#else
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "core.h"

namespace {

constexpr int kLogicalW = 400;
constexpr int kLogicalH = 860;
constexpr int kBtnY = kLogicalH - 76;   // top of the bottom button row
constexpr int kBtnH = 56;
constexpr float kPi = 3.14159265f;

struct Color { Uint8 r, g, b; };

// Dark theme with a saffron accent
constexpr Color kBg        { 14,  16,  21};
constexpr Color kCard      { 24,  28,  36};
constexpr Color kCard2     { 36,  41,  52};
constexpr Color kLine      { 52,  58,  72};
constexpr Color kInk       {244, 245, 247};
constexpr Color kMuted     {140, 148, 162};
constexpr Color kAccent    {255, 159,  28};
constexpr Color kAccentInk { 28,  18,   4};
constexpr Color kGreen     { 61, 220, 151};
constexpr Color kBlue      { 78, 168, 255};
constexpr Color kPink      {255, 107, 139};
constexpr Color kRed       {255,  93,  93};

constexpr Color kAvatarColors[] = {kAccent, kGreen, kBlue, kPink, {180, 140, 255}, {255, 214, 10}};

Color mix(Color a, Color b, float t) {
    return Color{static_cast<Uint8>(a.r + (b.r - a.r) * t),
                 static_cast<Uint8>(a.g + (b.g - a.g) * t),
                 static_cast<Uint8>(a.b + (b.b - a.b) * t)};
}

struct Rect {
    int x, y, w, h;
    bool has(int px, int py) const {
        return px >= x && px < x + w && py >= y && py < y + h;
    }
};

enum class Align { Left, Center, Right };
enum class Screen { Diary, Search, Nutrients };

struct Fonts {
    TTF_Font* title = nullptr;    // bold 22
    TTF_Font* body = nullptr;     // 18
    TTF_Font* bodyB = nullptr;    // bold 18
    TTF_Font* small = nullptr;    // 14
    TTF_Font* smallB = nullptr;   // bold 14
    TTF_Font* big = nullptr;      // bold 34
    TTF_Font* huge = nullptr;     // bold 48
};

struct Button {
    Rect r;
    std::function<void()> onTap;
};

// Daily reference values (FDA, 2,000 kcal diet), in the units of kNutrients.
// limit = nutrient to keep under the value rather than reach.
struct DailyValue { const char* key; float amount; bool limit; };
constexpr DailyValue kDailyValues[] = {
    {"KCAL", 2000, false},     {"PROTEIN", 50, false},    {"FAT", 78, true},
    {"SAT_FAT", 20, true},     {"CARBS", 275, false},     {"SUGAR", 50, true},
    {"FIBER", 28, false},      {"CHOL", 300, true},       {"SODIUM", 2300, true},
    {"POTASSIUM", 4700, false},{"CALCIUM", 1300, false},  {"IRON", 18, false},
    {"MAGNESIUM", 420, false}, {"PHOSPHORUS", 1250, false},{"ZINC", 11, false},
    {"SELENIUM", 55, false},   {"VIT_A", 900, false},     {"VIT_C", 90, false},
    {"VIT_D", 20, false},      {"VIT_E", 15, false},      {"VIT_K", 120, false},
    {"THIAMIN", 1.2f, false},  {"RIBOFLAVIN", 1.3f, false},{"NIACIN", 16, false},
    {"FOLATE", 400, false},    {"VIT_B12", 2.4f, false},
};

// Open a font at a size scaled to the device, so text stays sharp.
TTF_Font* openFont(int basePt, float scale, bool bold) {
    static const char* candidates[] = {
        "/system/fonts/Roboto-Regular.ttf",       // Android
        "/system/fonts/NotoSans-Regular.ttf",     // Android
        "/system/fonts/DroidSans.ttf",            // older Android
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",  // Linux
        "/Library/Fonts/Arial.ttf",               // macOS
        "C:\\Windows\\Fonts\\arial.ttf",          // Windows
        "font.ttf",                               // put a font next to the app
    };
    const int pt = static_cast<int>(basePt * scale + 0.5f);
    for (const char* path : candidates) {
        if (TTF_Font* f = TTF_OpenFont(path, pt)) {
            if (bold) TTF_SetFontStyle(f, TTF_STYLE_BOLD);
            return f;
        }
    }
    return nullptr;
}

int nutrientIndex(const char* key) {
    for (std::size_t i = 0; i < kNutrientCount; ++i) {
        if (std::strcmp(kNutrients[i].key, key) == 0) return static_cast<int>(i);
    }
    return -1;
}

const DailyValue* dailyValueFor(const char* key) {
    for (const DailyValue& d : kDailyValues) {
        if (std::strcmp(d.key, key) == 0) return &d;
    }
    return nullptr;
}

// Remove one UTF-8 character from the end of a string
void popUtf8(std::string& s) {
    if (s.empty()) return;
    s.pop_back();
    while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) s.pop_back();
}

class App {
public:
    App(SDL_Renderer* ren, Fonts fonts, float scale, std::string savePath)
        : ren_(ren), f_(fonts), scale_(scale), path_(std::move(savePath)) {
        tracker_.load(path_);
        viewDate_ = todayString();
        kcalIdx_ = nutrientIndex("KCAL");
        protIdx_ = nutrientIndex("PROTEIN");
        carbIdx_ = nutrientIndex("CARBS");
        fatIdx_ = nutrientIndex("FAT");
        SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);
    }

    // ---------- Frame ----------

    void draw() {
        buttons_.clear();
        listRect_ = Rect{0, 0, 0, 0};
        chipRect_ = Rect{0, 0, 0, 0};
        maxScroll_ = 0;
        maxChipScroll_ = 0;

        setColor(kBg);
        SDL_RenderClear(ren_);

        switch (screen_) {
            case Screen::Diary:     drawDiary(); break;
            case Screen::Search:    drawSearch(); break;
            case Screen::Nutrients: drawNutrients(); break;
        }
        clearClip();
    }

    // ---------- Input ----------

    void pointerDown(int px, int py) {
        pressed_ = true;
        dragging_ = false;
        pressX_ = px;
        pressY_ = py;
        pressScroll_ = scroll_;
        pressChipScroll_ = chipScroll_;
        pressInList_ = listRect_.has(px, py);
        pressInChips_ = chipRect_.has(px, py);
    }

    void pointerMove(int px, int py) {
        if (!pressed_) return;
        const int dx = px - pressX_;
        const int dy = py - pressY_;
        if (!dragging_ && (std::abs(dx) > 8 || std::abs(dy) > 8)) dragging_ = true;
        if (dragging_ && pressInChips_) {
            chipScroll_ = std::max(0, std::min(pressChipScroll_ - dx, maxChipScroll_));
        } else if (dragging_ && pressInList_) {
            scroll_ = clampScroll(pressScroll_ - dy);
        }
    }

    void pointerUp(int px, int py) {
        const bool wasTap = pressed_ && !dragging_;
        pressed_ = false;
        if (!wasTap) return;
        // Later-drawn buttons are on top, so search from the end
        for (auto it = buttons_.rbegin(); it != buttons_.rend(); ++it) {
            if (it->r.has(px, py)) {
                if (it->onTap) it->onTap();
                break;
            }
        }
    }

    void wheel(int dy) {
        scroll_ = clampScroll(scroll_ - dy * 40);
    }

    void typed(const char* text) {
        if (screen_ != Screen::Search) return;
        if (chosen_ < 0) {
            query_ += text;
            runSearch();
        } else {
            appendAmountKey(text);
        }
    }

    void key(SDL_Keycode k) {
        if (k == SDLK_BACKSPACE) {
            if (screen_ == Screen::Search && chosen_ < 0) {
                popUtf8(query_);
                runSearch();
            } else if (screen_ == Screen::Search) {
                freshAmount_ = false;
                if (!amount_.empty()) amount_.pop_back();
            }
        } else if (k == SDLK_RETURN || k == SDLK_KP_ENTER) {
            if (screen_ == Screen::Search && chosen_ >= 0) addChosen();
        }
    }

    // Android back button (and Esc on desktop). Returns false if the app should close.
    bool handleBackKey() {
        if (screen_ == Screen::Diary) return false;
        navigateBack();
        return true;
    }

private:
    // ---------- Navigation ----------

    void goDiary() {
        screen_ = Screen::Diary;
        scroll_ = 0;
        pendingDelete_ = -1;
        chosen_ = -1;
        SDL_StopTextInput();
    }

    void runSearch() {
        results_ = Tracker::search(query_, region_, region_ > 0 ? 300 : 40);
        scroll_ = 0;
    }

    void openSearch() {
        screen_ = Screen::Search;
        query_.clear();
        region_ = 0;
        chipScroll_ = 0;
        chosen_ = -1;
        runSearch();
        SDL_StartTextInput();
    }

    void openNutrients() {
        screen_ = Screen::Nutrients;
        scroll_ = 0;
        pendingDelete_ = -1;
        SDL_StopTextInput();
    }

    void navigateBack() {
        if (screen_ == Screen::Search && chosen_ >= 0) {
            chosen_ = -1;
            scroll_ = 0;
        } else {
            goDiary();
        }
    }

    void shiftView(int days) {
        if (days > 0 && viewDate_ == todayString()) return;  // no future days
        viewDate_ = shiftDate(viewDate_, days);
        scroll_ = 0;
        pendingDelete_ = -1;
    }

    // ---------- Actions ----------

    void save() {
        if (!tracker_.save(path_)) SDL_Log("Could not save diary to %s", path_.c_str());
    }

    void chooseFood(std::size_t foodIndex) {
        chosen_ = static_cast<int>(foodIndex);
        unit_ = 0;
        amount_ = "100";
        freshAmount_ = true;
        scroll_ = 0;
    }

    // Switch between grams (0) and a bowl size (1 = small, 2 = medium, 3 = large)
    void setUnit(int unit) {
        if (unit == unit_) return;
        unit_ = unit;
        amount_ = unit == 0 ? "100" : "1";
        freshAmount_ = true;
    }

    void setRegion(int region) {
        if (region == region_) return;
        region_ = region;
        runSearch();
    }

    void addChosen() {
        const float g = gramsEntered();
        if (chosen_ < 0 || g <= 0) return;
        tracker_.addEntry(DiaryEntry{viewDate_, kFoods[chosen_].name, g});
        save();
        goDiary();
    }

    void onEntryTap(int entryIndex) {
        // Two taps to delete, so a stray tap does not remove food
        if (pendingDelete_ == entryIndex) {
            tracker_.removeEntry(static_cast<std::size_t>(entryIndex));
            save();
            pendingDelete_ = -1;
        } else {
            pendingDelete_ = entryIndex;
        }
    }

    float amountValue() const {
        return std::strtof(amount_.c_str(), nullptr);
    }

    // Grams for the amount typed. In bowl mode this is bowls x grams per bowl for
    // this food (0 if the food has no bowl size).
    float gramsEntered() const {
        const float a = amountValue();
        if (unit_ == 0) return a;
        if (chosen_ < 0) return 0.0f;
        const float perBowl = bowlGrams(kFoods[chosen_], kBowls[unit_ - 1].ml);
        return perBowl > 0 ? a * perBowl : 0.0f;
    }

    void appendAmountKey(const std::string& s) {
        if (s.size() != 1) return;
        const char c = s[0];
        if (!(std::isdigit(static_cast<unsigned char>(c)) || c == '.')) return;
        if (c == '.' && !freshAmount_ && amount_.find('.') != std::string::npos) return;
        if (freshAmount_) {
            amount_ = (c == '.') ? "0." : std::string(1, c);
            freshAmount_ = false;
            return;
        }
        if (amount_.size() >= 6) return;
        if (amount_ == "0" && c != '.') {
            amount_ = std::string(1, c);
        } else {
            amount_ += c;
        }
    }

    int clampScroll(int v) const {
        return std::max(0, std::min(v, maxScroll_));
    }

    // ---------- Drawing primitives ----------
    // SDL already converts mouse and touch positions into the 400 x 860 layout
    // space when SDL_RenderSetLogicalSize is used, so no conversion is needed.

    void setColor(Color c, Uint8 a = 255) { SDL_SetRenderDrawColor(ren_, c.r, c.g, c.b, a); }

    void fill(Rect r, Color c) {
        setColor(c);
        SDL_Rect s{r.x, r.y, r.w, r.h};
        SDL_RenderFillRect(ren_, &s);
    }

    void setClip(Rect r) {
        SDL_Rect s{r.x, r.y, r.w, r.h};
        SDL_RenderSetClipRect(ren_, &s);
    }

    void clearClip() { SDL_RenderSetClipRect(ren_, nullptr); }

    static SDL_Vertex vertex(float x, float y, Color c) {
        SDL_Vertex v;
        v.position.x = x;
        v.position.y = y;
        v.color = SDL_Color{c.r, c.g, c.b, 255};
        v.tex_coord.x = 0;
        v.tex_coord.y = 0;
        return v;
    }

    // Convex polygon drawn as a triangle fan around its first vertex
    void fan(const std::vector<SDL_Vertex>& v) {
        if (v.size() < 3) return;
        std::vector<int> idx;
        idx.reserve((v.size() - 2) * 3);
        for (std::size_t i = 1; i + 1 < v.size(); ++i) {
            idx.push_back(0);
            idx.push_back(static_cast<int>(i));
            idx.push_back(static_cast<int>(i + 1));
        }
        SDL_RenderGeometry(ren_, nullptr, v.data(), static_cast<int>(v.size()), idx.data(),
                           static_cast<int>(idx.size()));
    }

    void roundRect(Rect r, int radius, Color c) {
        radius = std::max(0, std::min(radius, std::min(r.w, r.h) / 2));
        if (radius == 0) { fill(r, c); return; }
        const int seg = 7;
        std::vector<SDL_Vertex> v;
        v.reserve(4 * (seg + 1) + 1);
        v.push_back(vertex(r.x + r.w / 2.0f, r.y + r.h / 2.0f, c));
        const float cx[4] = {r.x + radius * 1.0f, r.x + r.w - radius * 1.0f,
                             r.x + r.w - radius * 1.0f, r.x + radius * 1.0f};
        const float cy[4] = {r.y + radius * 1.0f, r.y + radius * 1.0f,
                             r.y + r.h - radius * 1.0f, r.y + r.h - radius * 1.0f};
        const float start[4] = {180.0f, 270.0f, 0.0f, 90.0f};
        for (int corner = 0; corner < 4; ++corner) {
            for (int i = 0; i <= seg; ++i) {
                const float a = (start[corner] + 90.0f * i / seg) * kPi / 180.0f;
                v.push_back(vertex(cx[corner] + radius * std::cos(a), cy[corner] + radius * std::sin(a), c));
            }
        }
        v.push_back(v[1]);   // close the fan
        fan(v);
    }

    void circle(float cx, float cy, float radius, Color c) {
        const int n = 40;
        std::vector<SDL_Vertex> v;
        v.push_back(vertex(cx, cy, c));
        for (int i = 0; i <= n; ++i) {
            const float a = 2.0f * kPi * i / n;
            v.push_back(vertex(cx + radius * std::cos(a), cy + radius * std::sin(a), c));
        }
        fan(v);
    }

    // Ring segment from startDeg sweeping sweepDeg clockwise (0 deg = 3 o'clock)
    void arc(float cx, float cy, float outer, float inner, float startDeg, float sweepDeg, Color c) {
        if (sweepDeg <= 0.0f) return;
        const int n = std::max(2, static_cast<int>(sweepDeg / 4.0f));
        std::vector<SDL_Vertex> v;
        std::vector<int> idx;
        for (int i = 0; i <= n; ++i) {
            const float a = (startDeg + sweepDeg * i / n) * kPi / 180.0f;
            v.push_back(vertex(cx + outer * std::cos(a), cy + outer * std::sin(a), c));
            v.push_back(vertex(cx + inner * std::cos(a), cy + inner * std::sin(a), c));
        }
        for (int i = 0; i < n; ++i) {
            const int a = 2 * i;
            idx.insert(idx.end(), {a, a + 1, a + 2, a + 1, a + 3, a + 2});
        }
        SDL_RenderGeometry(ren_, nullptr, v.data(), static_cast<int>(v.size()), idx.data(),
                           static_cast<int>(idx.size()));
    }

    void thickLine(float x1, float y1, float x2, float y2, float w, Color c) {
        const float dx = x2 - x1, dy = y2 - y1;
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len < 0.01f) return;
        const float nx = -dy / len * w / 2.0f, ny = dx / len * w / 2.0f;
        std::vector<SDL_Vertex> v = {vertex(x1 + nx, y1 + ny, c), vertex(x2 + nx, y2 + ny, c),
                                     vertex(x2 - nx, y2 - ny, c), vertex(x1 - nx, y1 - ny, c)};
        fan(v);
        circle(x1, y1, w / 2.0f, c);
        circle(x2, y2, w / 2.0f, c);
    }

    // Progress bar with rounded ends
    void bar(Rect r, float ratio, Color c) {
        roundRect(r, r.h / 2, kCard2);
        ratio = std::max(0.0f, std::min(1.0f, ratio));
        const int w = static_cast<int>(r.w * ratio);
        if (w > 0) roundRect(Rect{r.x, r.y, std::max(w, r.h), r.h}, r.h / 2, c);
    }

    // ---------- Icons ----------

    void chevron(float cx, float cy, bool left, Color c) {
        const float d = left ? -1.0f : 1.0f;
        thickLine(cx - 4 * d, cy - 8, cx + 4 * d, cy, 3.0f, c);
        thickLine(cx + 4 * d, cy, cx - 4 * d, cy + 8, 3.0f, c);
    }

    void plusIcon(float cx, float cy, float size, Color c) {
        thickLine(cx - size, cy, cx + size, cy, 3.0f, c);
        thickLine(cx, cy - size, cx, cy + size, 3.0f, c);
    }

    void searchIcon(float cx, float cy, Color c) {
        arc(cx - 2, cy - 2, 9.5f, 7.0f, 0, 360, c);
        thickLine(cx + 5, cy + 5, cx + 10, cy + 10, 3.0f, c);
    }

    // ---------- Text ----------

    int textWidth(const std::string& s, TTF_Font* f) const {
        int w = 0, h = 0;
        if (s.empty() || TTF_SizeUTF8(f, s.c_str(), &w, &h) != 0) return 0;
        return static_cast<int>(w / scale_);
    }

    int lineHeight(TTF_Font* f) const {
        return static_cast<int>(TTF_FontHeight(f) / scale_);
    }

    // Draw text with its top-left (or top-center / top-right) at (x, y)
    void text(const std::string& s, TTF_Font* f, Color c, int x, int y, Align a = Align::Left) {
        if (s.empty()) return;
        SDL_Surface* surf = TTF_RenderUTF8_Blended(f, s.c_str(), SDL_Color{c.r, c.g, c.b, 255});
        if (!surf) return;
        SDL_Texture* tex = SDL_CreateTextureFromSurface(ren_, surf);
        const int w = static_cast<int>(surf->w / scale_);
        const int h = static_cast<int>(surf->h / scale_);
        SDL_FreeSurface(surf);
        if (!tex) return;
        int left = x;
        if (a == Align::Center) left = x - w / 2;
        else if (a == Align::Right) left = x - w;
        SDL_Rect dst{left, y, w, h};
        SDL_RenderCopy(ren_, tex, nullptr, &dst);
        SDL_DestroyTexture(tex);
    }

    // Draw text vertically centered inside a box
    void textIn(const std::string& s, TTF_Font* f, Color c, Rect r, Align a = Align::Left) {
        const int y = r.y + (r.h - lineHeight(f)) / 2;
        int x = r.x;
        if (a == Align::Center) x = r.x + r.w / 2;
        else if (a == Align::Right) x = r.x + r.w;
        text(s, f, c, x, y, a);
    }

    // Shorten text with "..." so it fits in maxW pixels
    std::string fit(const std::string& s, TTF_Font* f, int maxW) const {
        if (textWidth(s, f) <= maxW) return s;
        std::string t = s;
        while (!t.empty()) {
            popUtf8(t);
            if (textWidth(t + "...", f) <= maxW) return t + "...";
        }
        return "...";
    }

    // ---------- Widgets ----------

    void button(Rect r, std::function<void()> fn) {
        buttons_.push_back(Button{r, std::move(fn)});
    }

    // Tap target for a list row, limited to the visible part of the list
    void rowButton(int rowTop, int rowH, std::function<void()> fn) {
        const int top = std::max(rowTop, listRect_.y);
        const int bottom = std::min(rowTop + rowH, listRect_.y + listRect_.h);
        if (bottom > top) button(Rect{listRect_.x, top, listRect_.w, bottom - top}, std::move(fn));
    }

    void primary(Rect r, const std::string& label, std::function<void()> fn) {
        roundRect(r, r.h / 2, kAccent);
        textIn(label, f_.bodyB, kAccentInk, r, Align::Center);
        button(r, std::move(fn));
    }

    void secondary(Rect r, const std::string& label, std::function<void()> fn) {
        roundRect(r, r.h / 2, kCard2);
        textIn(label, f_.bodyB, kInk, r, Align::Center);
        button(r, std::move(fn));
    }

    void disabledButton(Rect r, const std::string& label) {
        roundRect(r, r.h / 2, kCard);
        textIn(label, f_.bodyB, kLine, r, Align::Center);
    }

    // Round icon button used in headers
    void roundIconButton(Rect r, bool left, bool enabled, std::function<void()> fn) {
        circle(r.x + r.w / 2.0f, r.y + r.h / 2.0f, r.w / 2.0f, kCard);
        chevron(r.x + r.w / 2.0f, r.y + r.h / 2.0f, left, enabled ? kInk : kLine);
        if (enabled) button(r, std::move(fn));
    }

    void header(const std::string& title) {
        roundIconButton(Rect{16, 28, 44, 44}, true, true, [this] { navigateBack(); });
        textIn(title, f_.title, kInk, Rect{60, 28, kLogicalW - 120, 44}, Align::Center);
    }

    std::string amountText(float v, const char* unit) const {
        char buf[48];
        if (v >= 10) std::snprintf(buf, sizeof buf, "%.0f %s", v, unit);
        else if (v >= 1) std::snprintf(buf, sizeof buf, "%.1f %s", v, unit);
        else std::snprintf(buf, sizeof buf, "%.2f %s", v, unit);
        return buf;
    }

    static float amountAt(const DayTotals& t, int idx) {
        return idx < 0 ? 0.0f : t.amount[static_cast<std::size_t>(idx)];
    }

    static Color avatarColor(const std::string& name) {
        unsigned h = 7;
        for (char ch : name) h = h * 31u + static_cast<unsigned char>(ch);
        return kAvatarColors[h % (sizeof kAvatarColors / sizeof kAvatarColors[0])];
    }

    void avatar(float cx, float cy, const std::string& name) {
        const Color c = avatarColor(name);
        circle(cx, cy, 21, mix(kCard, c, 0.22f));
        std::string letter = "-";
        if (!name.empty() && std::isalpha(static_cast<unsigned char>(name[0]))) {
            letter = std::string(1, static_cast<char>(std::toupper(static_cast<unsigned char>(name[0]))));
        }
        textIn(letter, f_.bodyB, c, Rect{static_cast<int>(cx) - 21, static_cast<int>(cy) - 21, 42, 42}, Align::Center);
    }

    // ---------- Diary screen ----------

    void drawDiary() {
        const int W = kLogicalW;
        const bool isToday = viewDate_ == todayString();

        // Header: brand, date, previous / next day
        textIn("KALZ", f_.smallB, kAccent, Rect{0, 14, W, 18}, Align::Center);
        roundIconButton(Rect{16, 36, 44, 44}, true, true, [this] { shiftView(-1); });
        roundIconButton(Rect{W - 60, 36, 44, 44}, false, !isToday, [this] { shiftView(1); });
        textIn(isToday ? "Today" : viewDate_, f_.title, kInk, Rect{60, 36, W - 120, 44}, Align::Center);

        const DayTotals totals = tracker_.totalsForDate(viewDate_);
        const float kcal = amountAt(totals, kcalIdx_);
        const int goal = static_cast<int>(tracker_.calorieGoal);
        const bool over = goal > 0 && kcal > goal;

        // Hero card: calorie ring and goal numbers
        roundRect(Rect{16, 92, W - 32, 200}, 26, kCard);
        const float cx = 108, cy = 192;
        arc(cx, cy, 72, 58, 0, 360, kCard2);
        const float ratio = goal > 0 ? std::min(1.0f, kcal / goal) : 0.0f;
        const Color ringColor = over ? kRed : kAccent;
        if (ratio > 0.0f) {
            arc(cx, cy, 72, 58, -90, 360.0f * ratio, ringColor);
            circle(cx, cy - 65, 7, ringColor);   // rounded start cap
            const float endA = (-90.0f + 360.0f * ratio) * kPi / 180.0f;
            circle(cx + 65 * std::cos(endA), cy + 65 * std::sin(endA), 7, ringColor);
        }
        textIn(std::to_string(static_cast<int>(std::lround(kcal))), f_.big, kInk,
               Rect{36, 166, 144, 40}, Align::Center);
        textIn("kcal eaten", f_.small, kMuted, Rect{36, 204, 144, 20}, Align::Center);

        text("GOAL", f_.smallB, kMuted, 208, 122);
        text(std::to_string(goal), f_.big, kInk, 208, 140);
        text(over ? "OVER BY" : "REMAINING", f_.smallB, kMuted, 208, 202);
        const int remaining = static_cast<int>(std::lround(std::abs(goal - kcal)));
        text(std::to_string(remaining), f_.big, over ? kRed : kGreen, 208, 220);

        // Macro card: share of calories from protein, carbs and fat
        roundRect(Rect{16, 304, W - 32, 100}, 22, kCard);
        const float pro = amountAt(totals, protIdx_);
        const float carb = amountAt(totals, carbIdx_);
        const float fat = amountAt(totals, fatIdx_);
        const float macroKcal = pro * 4 + carb * 4 + fat * 9;
        struct Macro { const char* label; float grams; float kcal; Color color; };
        const Macro macros[3] = {{"Protein", pro, pro * 4, kGreen},
                                 {"Carbs", carb, carb * 4, kBlue},
                                 {"Fat", fat, fat * 9, kPink}};
        for (int i = 0; i < 3; ++i) {
            const int x = 34 + i * 116;
            text(macros[i].label, f_.smallB, macros[i].color, x, 318);
            text(amountText(macros[i].grams, "g"), f_.bodyB, kInk, x, 338);
            bar(Rect{x, 372, 96, 6}, macroKcal > 0 ? macros[i].kcal / macroKcal : 0.0f, macros[i].color);
        }

        // Entries for the day
        text(isToday ? "TODAY'S FOOD" : "FOOD", f_.smallB, kMuted, 24, 420);
        const int listTop = 446;
        const int listBottom = kBtnY - 10;
        const int rowH = 74;
        listRect_ = Rect{0, listTop, W, listBottom - listTop};

        const std::vector<std::size_t> idxs = tracker_.entriesForDate(viewDate_);
        maxScroll_ = std::max(0, static_cast<int>(idxs.size()) * rowH - listRect_.h);
        scroll_ = clampScroll(scroll_);

        setClip(listRect_);
        if (idxs.empty()) {
            textIn("Nothing logged yet", f_.body, kMuted, Rect{0, listTop, W, 60}, Align::Center);
            textIn("Tap Add food to start", f_.small, kMuted, Rect{0, listTop + 36, W, 30}, Align::Center);
        }
        for (std::size_t n = 0; n < idxs.size(); ++n) {
            const int entryIndex = static_cast<int>(idxs[n]);
            const DiaryEntry& e = tracker_.entries()[idxs[n]];
            const FoodRecord* food = Tracker::findFood(e.food);
            const int rowTop = listTop + static_cast<int>(n) * rowH - scroll_;
            if (rowTop + rowH <= listTop || rowTop >= listBottom) continue;

            const bool pending = pendingDelete_ == entryIndex;
            roundRect(Rect{16, rowTop, W - 32, 66}, 18, pending ? mix(kCard, kRed, 0.18f) : kCard);
            avatar(54, rowTop + 33, e.food);
            text(fit(e.food, f_.body, 208), f_.body, kInk, 86, rowTop + 11);

            const float entryKcal = food ? food->per100g[kcalIdx_] * e.grams / 100.0f : 0.0f;
            if (pending) {
                text("Tap again to remove", f_.small, kRed, 86, rowTop + 38);
            } else {
                text(amountText(e.grams, "g"), f_.small, kMuted, 86, rowTop + 38);
            }
            text(std::to_string(static_cast<int>(std::lround(entryKcal))), f_.bodyB, kInk,
                 W - 34, rowTop + 12, Align::Right);
            text("kcal", f_.small, kMuted, W - 34, rowTop + 38, Align::Right);
            rowButton(rowTop, rowH, [this, entryIndex] { onEntryTap(entryIndex); });
        }
        clearClip();

        // Bottom buttons
        const Rect add{16, kBtnY, 232, kBtnH};
        primary(add, "Add food", [this] { openSearch(); });
        plusIcon(add.x + 52, add.y + add.h / 2.0f, 8, kAccentInk);
        secondary(Rect{256, kBtnY, 128, kBtnH}, "Nutrients", [this] { openNutrients(); });
    }

    // ---------- Add food screen ----------

    void drawSearch() {
        header("Add food");
        if (chosen_ < 0) drawSearchPick();
        else drawAmountEntry();
    }

    void drawSearchPick() {
        const int W = kLogicalW;

        // Search box
        const Rect box{16, 88, W - 32, 48};
        roundRect(box, 24, kCard);
        searchIcon(box.x + 28, box.y + 24, kMuted);
        const Rect inside{box.x + 52, box.y, box.w - 68, box.h};
        if (query_.empty()) textIn("Search foods or dishes", f_.body, kMuted, inside);
        else textIn(fit(query_, f_.body, inside.w), f_.body, kInk, inside);

        // Region chips (drag sideways to scroll)
        chipRect_ = Rect{0, 148, W, 40};
        setClip(chipRect_);
        int x = 16 - chipScroll_;
        for (int i = 0; i < kRegionCount; ++i) {
            const std::string label = i == 0 ? "All" : kRegions[i];
            const int w = textWidth(label, f_.smallB) + 28;
            const Rect r{x, 152, w, 32};
            const bool selected = i == region_;
            roundRect(r, 16, selected ? kAccent : kCard);
            textIn(label, f_.smallB, selected ? kAccentInk : kMuted, r, Align::Center);
            button(Rect{std::max(r.x, 0), r.y, r.w, r.h}, [this, i] { setRegion(i); });
            x += w + 8;
        }
        maxChipScroll_ = std::max(0, x + chipScroll_ + 8 - W);
        chipScroll_ = std::min(chipScroll_, maxChipScroll_);
        clearClip();

        const int listTop = 200;
        const int rowH = 70;
        listRect_ = Rect{0, listTop, W, kLogicalH - listTop};
        maxScroll_ = std::max(0, static_cast<int>(results_.size()) * rowH - listRect_.h + 8);
        scroll_ = clampScroll(scroll_);

        setClip(listRect_);
        if (results_.empty()) {
            textIn("No matches", f_.body, kMuted, Rect{0, listTop, W, 80}, Align::Center);
        }
        for (std::size_t n = 0; n < results_.size(); ++n) {
            const std::size_t foodIndex = results_[n];
            const FoodRecord& food = kFoods[foodIndex];
            const int rowTop = listTop + static_cast<int>(n) * rowH - scroll_;
            if (rowTop + rowH <= listTop || rowTop >= kLogicalH) continue;

            roundRect(Rect{16, rowTop, W - 32, 62}, 18, kCard);
            text(fit(food.name, f_.body, 256), f_.body, kInk, 32, rowTop + 10);
            std::string detail = food.region > 0 ? kRegions[food.region] : "USDA data";
            if (food.estimate) detail += "  ·  estimate";
            text(detail, f_.small, food.region > 0 ? kAccent : kMuted, 32, rowTop + 35);
            const int kcal = static_cast<int>(std::lround(food.per100g[kcalIdx_]));
            text(std::to_string(kcal), f_.bodyB, kInk, W - 32, rowTop + 10, Align::Right);
            text("kcal/100g", f_.small, kMuted, W - 32, rowTop + 35, Align::Right);
            rowButton(rowTop, rowH, [this, foodIndex] { chooseFood(foodIndex); });
        }
        clearClip();
    }

    void drawAmountEntry() {
        const int W = kLogicalW;
        const FoodRecord& food = kFoods[chosen_];
        const float g = gramsEntered();
        const float amount = amountValue();

        textIn(fit(food.name, f_.bodyB, W - 40), f_.bodyB, kInk, Rect{20, 82, W - 40, 26}, Align::Center);
        std::string sub;
        if (food.region > 0) sub = kRegions[food.region];
        if (food.estimate) sub += std::string(sub.empty() ? "" : "  ·  ") + "estimated from USDA ingredients";
        if (!sub.empty()) textIn(sub, f_.small, kAccent, Rect{20, 108, W - 40, 20}, Align::Center);

        // Amount being typed, in grams or bowls
        roundRect(Rect{16, 136, W - 32, 98}, 24, kCard);
        const std::string unitWord = unit_ == 0 ? " g" : (amount == 1.0f ? " bowl" : " bowls");
        textIn((amount_.empty() ? std::string("0") : amount_) + unitWord, f_.huge, kInk,
               Rect{16, 142, W - 32, 58}, Align::Center);

        std::string caption;
        const float medium = bowlGrams(food, kBowls[1].ml);
        if (unit_ > 0) {
            const BowlSize& b = kBowls[unit_ - 1];
            caption = amountText(g, "g") + "  ·  " + b.label + " bowl (" +
                      std::to_string(static_cast<int>(b.ml)) + " ml)";
        } else if (medium > 0 && g > 0) {
            char buf[64];
            std::snprintf(buf, sizeof buf, "about %.1f medium bowl (200 ml)", g / medium);
            caption = buf;
        } else if (medium <= 0) {
            caption = "No bowl size for this food";
        }
        textIn(caption, f_.small, kMuted, Rect{16, 202, W - 32, 22}, Align::Center);

        // Unit selector: grams or a bowl size
        roundRect(Rect{16, 246, W - 32, 44}, 22, kCard);
        const char* unitLabels[4] = {"Grams", "Small", "Medium", "Large"};
        for (int i = 0; i < 4; ++i) {
            const Rect r{16 + i * 92, 246, 92, 44};
            const bool available = i == 0 || bowlGrams(food, kBowls[i - 1].ml) > 0;
            const bool selected = i == unit_;
            if (selected) roundRect(Rect{r.x + 3, r.y + 3, r.w - 6, r.h - 6}, 19, kAccent);
            textIn(unitLabels[i], f_.smallB, selected ? kAccentInk : (available ? kInk : kLine), r, Align::Center);
            if (available) button(r, [this, i] { setUnit(i); });
        }

        // Quick amounts
        const char* quickGrams[] = {"50", "100", "150", "200"};
        const char* quickBowls[] = {"0.5", "1", "1.5", "2"};
        for (int i = 0; i < 4; ++i) {
            const Rect r{16 + i * 94, 302, 86, 36};
            roundRect(r, 18, kCard2);
            const std::string value = unit_ == 0 ? quickGrams[i] : quickBowls[i];
            textIn(value, f_.smallB, kInk, r, Align::Center);
            button(r, [this, value] { amount_ = value; freshAmount_ = true; });
        }

        // Number pad
        const char* keys[4][3] = {
            {"1", "2", "3"},
            {"4", "5", "6"},
            {"7", "8", "9"},
            {".", "0", "Del"},
        };
        for (int row = 0; row < 4; ++row) {
            for (int col = 0; col < 3; ++col) {
                const Rect r{16 + col * 125, 350 + row * 60, 117, 52};
                const std::string key = keys[row][col];
                roundRect(r, 16, key == "Del" ? kCard2 : kCard);
                textIn(key, f_.bodyB, kInk, r, Align::Center);
                if (key == "Del") {
                    button(r, [this] {
                        freshAmount_ = false;
                        if (!amount_.empty()) amount_.pop_back();
                    });
                } else {
                    button(r, [this, key] { appendAmountKey(key); });
                }
            }
        }

        // Result for this amount
        roundRect(Rect{16, 604, W - 32, 130}, 24, kCard);
        const float kcal = food.per100g[kcalIdx_] * g / 100.0f;
        text(std::to_string(static_cast<int>(std::lround(kcal))), f_.big, kInk, 36, 616);
        text("kcal", f_.small, kMuted, 36 + textWidth(std::to_string(static_cast<int>(std::lround(kcal))), f_.big) + 8, 636);
        struct Macro { const char* label; int idx; Color color; };
        const Macro macros[3] = {{"Protein", protIdx_, kGreen}, {"Carbs", carbIdx_, kBlue}, {"Fat", fatIdx_, kPink}};
        for (int i = 0; i < 3; ++i) {
            const int x = 36 + i * 116;
            const float v = macros[i].idx < 0 ? -1.0f : food.per100g[macros[i].idx];
            text(macros[i].label, f_.smallB, macros[i].color, x, 670);
            text(v < 0 ? std::string("-") : amountText(v * g / 100.0f, "g"), f_.bodyB, kInk, x, 692);
        }

        // Buttons
        secondary(Rect{16, kBtnY, 128, kBtnH}, "Cancel", [this] { navigateBack(); });
        if (g > 0) {
            primary(Rect{152, kBtnY, 232, kBtnH}, "Add to diary", [this] { addChosen(); });
        } else {
            disabledButton(Rect{152, kBtnY, 232, kBtnH}, "Add to diary");
        }
    }

    // ---------- Nutrients screen ----------

    void drawNutrients() {
        const int W = kLogicalW;
        header("Nutrients");

        const bool isToday = viewDate_ == todayString();
        textIn(isToday ? "Today" : viewDate_, f_.smallB, kAccent, Rect{0, 80, W, 20}, Align::Center);
        textIn("Bars show % of the daily value (2,000 kcal diet)", f_.small, kMuted,
               Rect{0, 100, W, 20}, Align::Center);

        const DayTotals totals = tracker_.totalsForDate(viewDate_);
        const std::size_t count = tracker_.entriesForDate(viewDate_).size();

        const int listTop = 132;
        const int rowH = 74;
        listRect_ = Rect{0, listTop, W, kLogicalH - listTop};
        maxScroll_ = std::max(0, static_cast<int>(kNutrientCount) * rowH - listRect_.h + 8);
        scroll_ = clampScroll(scroll_);

        setClip(listRect_);
        for (std::size_t n = 0; n < kNutrientCount; ++n) {
            const int rowTop = listTop + static_cast<int>(n) * rowH - scroll_;
            if (rowTop + rowH <= listTop || rowTop >= kLogicalH) continue;

            roundRect(Rect{16, rowTop, W - 32, 66}, 18, kCard);
            text(kNutrients[n].label, f_.body, kInk, 32, rowTop + 10);

            if (totals.known[n] == 0) {
                text("no data", f_.small, kMuted, W - 32, rowTop + 12, Align::Right);
                continue;
            }
            std::string value = amountText(totals.amount[n], kNutrients[n].unit);
            if (static_cast<std::size_t>(totals.known[n]) < count) value += " *";
            text(value, f_.bodyB, kInk, W - 32, rowTop + 10, Align::Right);

            const DailyValue* dv = dailyValueFor(kNutrients[n].key);
            float reference = dv ? dv->amount : 0.0f;
            if (dv && std::strcmp(dv->key, "KCAL") == 0 && tracker_.calorieGoal > 0) {
                reference = static_cast<float>(tracker_.calorieGoal);
            }
            if (reference > 0) {
                const float ratio = totals.amount[n] / reference;
                Color c = kGreen;
                if (dv->limit) c = ratio > 1.0f ? kRed : kAccent;
                else if (ratio > 1.5f) c = kBlue;
                bar(Rect{32, rowTop + 44, W - 32 - 32 - 56, 8}, ratio, c);
                char pct[24];
                std::snprintf(pct, sizeof pct, "%d%%", static_cast<int>(std::lround(ratio * 100.0f)));
                text(pct, f_.smallB, c, W - 32, rowTop + 38, Align::Right);
            }
        }
        clearClip();
    }

    // ---------- State ----------

    SDL_Renderer* ren_;
    Fonts f_;
    float scale_;
    std::string path_;

    Tracker tracker_;
    std::string viewDate_;
    Screen screen_ = Screen::Diary;

    int kcalIdx_ = -1, protIdx_ = -1, carbIdx_ = -1, fatIdx_ = -1;

    // Scrolling (one vertical list and one chip row are visible at a time)
    int scroll_ = 0;
    int maxScroll_ = 0;
    Rect listRect_{0, 0, 0, 0};
    int chipScroll_ = 0;
    int maxChipScroll_ = 0;
    Rect chipRect_{0, 0, 0, 0};
    bool pressed_ = false;
    bool dragging_ = false;
    bool pressInList_ = false;
    bool pressInChips_ = false;
    int pressX_ = 0, pressY_ = 0, pressScroll_ = 0, pressChipScroll_ = 0;

    std::vector<Button> buttons_;

    int pendingDelete_ = -1;

    // Add food screen
    std::string query_;
    int region_ = 0;                // 0 = all, otherwise an index into kRegions
    std::vector<std::size_t> results_;
    int chosen_ = -1;               // index into kFoods, -1 = picking
    std::string amount_ = "100";    // typed number: grams, or bowls when unit_ > 0
    int unit_ = 0;                  // 0 = grams, 1 = small, 2 = medium, 3 = large bowl
    bool freshAmount_ = true;       // next digit replaces the amount
};

}  // namespace

int main(int, char**) {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }
    if (TTF_Init() != 0) {
        SDL_Log("TTF_Init failed: %s", TTF_GetError());
        return 1;
    }

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    SDL_Window* win = SDL_CreateWindow("Kalz", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       kLogicalW, kLogicalH, SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE);
    if (!win) {
        SDL_Log("SDL_CreateWindow failed: %s", SDL_GetError());
        return 1;
    }
    SDL_Renderer* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, 0);
    if (!ren) {
        SDL_Log("SDL_CreateRenderer failed: %s", SDL_GetError());
        return 1;
    }

    int pw = 0, ph = 0;
    SDL_GetRendererOutputSize(ren, &pw, &ph);
    const float scale = std::min(pw / static_cast<float>(kLogicalW), ph / static_cast<float>(kLogicalH));
    SDL_RenderSetLogicalSize(ren, kLogicalW, kLogicalH);

    Fonts fonts;
    fonts.title = openFont(22, scale, true);
    fonts.body = openFont(18, scale, false);
    fonts.bodyB = openFont(18, scale, true);
    fonts.small = openFont(14, scale, false);
    fonts.smallB = openFont(14, scale, true);
    fonts.big = openFont(34, scale, true);
    fonts.huge = openFont(48, scale, true);
    if (!fonts.title || !fonts.body || !fonts.bodyB || !fonts.small || !fonts.smallB || !fonts.big || !fonts.huge) {
        SDL_Log("No font found. Put a .ttf file named font.ttf next to the app. %s", TTF_GetError());
        return 1;
    }

    // Saved diary lives in the app's private storage folder
    char* prefPath = SDL_GetPrefPath("FoodTracker", "FoodTracker");
    const std::string savePath = prefPath ? std::string(prefPath) + "diary.txt" : std::string("diary.txt");
    SDL_free(prefPath);

    SDL_StopTextInput();
    App app(ren, fonts, scale, savePath);

    app.draw();
    SDL_RenderPresent(ren);

    bool running = true;
    SDL_Event e;
    while (running && SDL_WaitEvent(&e)) {
        switch (e.type) {
            case SDL_QUIT:
                running = false;
                break;
            case SDL_MOUSEBUTTONDOWN:
                if (e.button.button == SDL_BUTTON_LEFT) app.pointerDown(e.button.x, e.button.y);
                break;
            case SDL_MOUSEMOTION:
                if (e.motion.state & SDL_BUTTON_LMASK) app.pointerMove(e.motion.x, e.motion.y);
                break;
            case SDL_MOUSEBUTTONUP:
                if (e.button.button == SDL_BUTTON_LEFT) app.pointerUp(e.button.x, e.button.y);
                break;
            case SDL_MOUSEWHEEL:
                app.wheel(e.wheel.y);
                break;
            case SDL_TEXTINPUT:
                app.typed(e.text.text);
                break;
            case SDL_KEYDOWN:
                if (e.key.keysym.sym == SDLK_AC_BACK || e.key.keysym.sym == SDLK_ESCAPE) {
                    if (!app.handleBackKey()) running = false;
                } else {
                    app.key(e.key.keysym.sym);
                }
                break;
            default:
                break;
        }
        if (running) {
            app.draw();
            SDL_RenderPresent(ren);
        }
    }

    TTF_CloseFont(fonts.title);
    TTF_CloseFont(fonts.body);
    TTF_CloseFont(fonts.small);
    TTF_CloseFont(fonts.big);
    TTF_CloseFont(fonts.bodyB);
    TTF_CloseFont(fonts.smallB);
    TTF_CloseFont(fonts.huge);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    TTF_Quit();
    SDL_Quit();
    return 0;
}
