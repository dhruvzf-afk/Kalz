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
#include <cstdint>
#include <functional>
#include <unordered_map>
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

// Warm paper, soft black, one terracotta accent
constexpr Color kBg         {250, 247, 242};
constexpr Color kInk        { 33,  29,  25};
constexpr Color kMuted      {143, 134, 122};
constexpr Color kLine       {232, 226, 216};
constexpr Color kAccent     {201, 100,  66};
constexpr Color kWarn       {160,  52,  44};
constexpr Color kWhite      {255, 252, 248};
constexpr Color kCarb       { 96,  86,  74};
constexpr Color kFatColor   {214, 196, 168};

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
    TTF_Font* huge = nullptr;     // serif 56
};

struct Button {
    Rect r;
    std::function<void()> onTap;
    int radius;     // corner radius of the pressed highlight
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

enum class FontKind { Sans, SansBold, Serif };

// Open a font at a size scaled to the device, so text stays sharp. The app ships
// Inter (text) and Source Serif (headings); system fonts are the fallback.
TTF_Font* openFont(int basePt, float scale, FontKind kind) {
    static const char* sans[] = {"fonts/sans.ttf", "/system/fonts/Roboto-Regular.ttf",
        "/system/fonts/NotoSans-Regular.ttf", "/system/fonts/DroidSans.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/Library/Fonts/Arial.ttf",
        "C:\\Windows\\Fonts\\arial.ttf", "font.ttf"};
    static const char* sansBold[] = {"fonts/sans_bold.ttf"};
    static const char* serif[] = {"fonts/serif.ttf"};
    const char* const* list = sans;
    std::size_t count = sizeof sans / sizeof sans[0];
    if (kind == FontKind::SansBold) { list = sansBold; count = 1; }
    if (kind == FontKind::Serif) { list = serif; count = 1; }
    const int pt = static_cast<int>(basePt * scale + 0.5f);
    for (std::size_t i = 0; i < count; ++i) {
        if (TTF_Font* f = TTF_OpenFont(list[i], pt)) return f;
    }
    // Bundled bold or serif font missing: use the regular font, made bold
    if (kind != FontKind::Sans) {
        if (TTF_Font* f = openFont(basePt, scale, FontKind::Sans)) {
            TTF_SetFontStyle(f, TTF_STYLE_BOLD);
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
    ~App() { clearTextCache(); }
    App(const App&) = delete;
    App& operator=(const App&) = delete;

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

        // Pressed feedback: a soft tint over the button under the finger
        if (pressed_ && !dragging_) {
            for (auto it = buttons_.rbegin(); it != buttons_.rend(); ++it) {
                if (it->r.has(pressX_, pressY_)) {
                    roundRect(it->r, it->radius, kInk, 22);
                    break;
                }
            }
        }
    }

    // ---------- Input ----------

    void pointerDown(int px, int py) {
        pressed_ = true;
        dragging_ = false;
        flingV_ = 0.0f;
        lastMoveY_ = py;
        lastMoveT_ = SDL_GetTicks();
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
            // Track finger speed (px per ms) so the list keeps gliding after release
            const Uint32 now = SDL_GetTicks();
            if (now > lastMoveT_) {
                const float v = static_cast<float>(py - lastMoveY_) / static_cast<float>(now - lastMoveT_);
                flingV_ = 0.6f * flingV_ + 0.4f * v;
            }
            lastMoveY_ = py;
            lastMoveT_ = now;
        }
    }

    void pointerUp(int px, int py) {
        const bool wasTap = pressed_ && !dragging_;
        const bool wasListDrag = pressed_ && dragging_ && pressInList_;
        pressed_ = false;
        if (wasListDrag) {
            // A pause before letting go means no fling
            if (SDL_GetTicks() - lastMoveT_ > 80) flingV_ = 0.0f;
            return;
        }
        if (!wasTap) return;
        // Later-drawn buttons are on top, so search from the end
        for (auto it = buttons_.rbegin(); it != buttons_.rend(); ++it) {
            if (it->r.has(px, py)) {
                if (it->onTap) it->onTap();
                break;
            }
        }
    }

    // True while the list is still gliding after a flick
    bool animating() const { return std::abs(flingV_) > 0.03f; }

    void tick() {
        const Uint32 now = SDL_GetTicks();
        const float dt = static_cast<float>(std::min<Uint32>(now - lastTick_, 50));
        lastTick_ = now;
        if (pressed_ || !animating()) { if (!pressed_) flingV_ = 0.0f; return; }
        const int before = scroll_;
        scroll_ = clampScroll(scroll_ - static_cast<int>(std::lround(flingV_ * dt)));
        if (scroll_ == before) flingV_ = 0.0f;
        flingV_ *= std::exp(-dt / 320.0f);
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
        // Foods with a serving (an egg, a scoop, a roll) start in that unit
        unit_ = kFoods[foodIndex].servingG > 0 ? kServingUnit : 0;
        amount_ = unit_ == 0 ? "100" : "1";
        chipScroll_ = 0;
        freshAmount_ = true;
        scroll_ = 0;
    }

    // Switch the measuring unit (an index into kUnits)
    void setUnit(int unit) {
        if (unit == unit_) return;
        unit_ = unit;
        amount_ = quickAmounts(unit)[1];
        freshAmount_ = true;
    }

    // Four quick amounts for a unit; the second one is the starting amount
    static const char* const* quickAmounts(int unit) {
        static const char* const kGrams[] = {"50", "100", "150", "200"};
        static const char* const kOunces[] = {"2", "3", "4", "8"};
        static const char* const kSpoons[] = {"0.5", "1", "2", "3"};
        static const char* const kTbsp[] = {"0.5", "1", "2", "4"};
        static const char* const kBig[] = {"0.5", "1", "1.5", "2"};
        static const char* const kMl[] = {"100", "200", "250", "500"};
        static const char* const kServings[] = {"0.5", "1", "2", "3"};
        if (unit == kServingUnit) return kServings;
        if (unit == 0) return kGrams;
        if (unit == 1) return kOunces;
        if (unit == 2) return kSpoons;
        if (unit == 3) return kTbsp;
        if (unit == kMlUnit) return kMl;
        return kBig;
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

    // Grams for the amount typed, in the chosen unit (0 if the food has no density
    // and the unit is a volume).
    float gramsEntered() const {
        const float a = amountValue();
        if (chosen_ < 0) return 0.0f;
        const float per = gramsPerUnit(kFoods[chosen_], unit_);
        return per > 0 ? a * per : 0.0f;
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

    static SDL_Vertex vertex(float x, float y, Color c, Uint8 alpha = 255) {
        SDL_Vertex v;
        v.position.x = x;
        v.position.y = y;
        v.color = SDL_Color{c.r, c.g, c.b, alpha};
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

    void roundRect(Rect r, int radius, Color c, Uint8 alpha = 255) {
        radius = std::max(0, std::min(radius, std::min(r.w, r.h) / 2));
        if (radius == 0) {
            setColor(c, alpha);
            SDL_Rect q{r.x, r.y, r.w, r.h};
            SDL_RenderFillRect(ren_, &q);
            return;
        }
        const int seg = 7;
        std::vector<SDL_Vertex> v;
        v.reserve(4 * (seg + 1) + 1);
        v.push_back(vertex(r.x + r.w / 2.0f, r.y + r.h / 2.0f, c, alpha));
        const float cx[4] = {r.x + radius * 1.0f, r.x + r.w - radius * 1.0f,
                             r.x + r.w - radius * 1.0f, r.x + radius * 1.0f};
        const float cy[4] = {r.y + radius * 1.0f, r.y + radius * 1.0f,
                             r.y + r.h - radius * 1.0f, r.y + r.h - radius * 1.0f};
        const float start[4] = {180.0f, 270.0f, 0.0f, 90.0f};
        for (int corner = 0; corner < 4; ++corner) {
            for (int i = 0; i <= seg; ++i) {
                const float a = (start[corner] + 90.0f * i / seg) * kPi / 180.0f;
                v.push_back(vertex(cx[corner] + radius * std::cos(a), cy[corner] + radius * std::sin(a), c, alpha));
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
        roundRect(r, r.h / 2, kLine);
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

    // Draw text with its top-left (or top-center / top-right) at (x, y).
    // Rendered text is cached, which is what keeps scrolling smooth.
    void text(const std::string& s, TTF_Font* f, Color c, int x, int y, Align a = Align::Left) {
        if (s.empty()) return;
        char head[48];
        std::snprintf(head, sizeof head, "%llx|%02x%02x%02x|",
                      static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(f)), c.r, c.g, c.b);
        const std::string key = std::string(head) + s;

        auto it = textCache_.find(key);
        if (it == textCache_.end()) {
            if (textCache_.size() > 700) clearTextCache();
            SDL_Surface* surf = TTF_RenderUTF8_Blended(f, s.c_str(), SDL_Color{c.r, c.g, c.b, 255});
            if (!surf) return;
            SDL_Texture* tex = SDL_CreateTextureFromSurface(ren_, surf);
            CachedText entry{tex, static_cast<int>(surf->w / scale_), static_cast<int>(surf->h / scale_)};
            SDL_FreeSurface(surf);
            if (!tex) return;
            it = textCache_.emplace(key, entry).first;
        }
        const CachedText& t = it->second;
        int left = x;
        if (a == Align::Center) left = x - t.w / 2;
        else if (a == Align::Right) left = x - t.w;
        SDL_Rect dst{left, y, t.w, t.h};
        SDL_RenderCopy(ren_, t.tex, nullptr, &dst);
    }

    void clearTextCache() {
        for (auto& kv : textCache_) SDL_DestroyTexture(kv.second.tex);
        textCache_.clear();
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

    void button(Rect r, std::function<void()> fn, int radius = 0) {
        buttons_.push_back(Button{r, std::move(fn), radius});
    }

    // Tap target for a list row, limited to the visible part of the list
    void rowButton(int rowTop, int rowH, std::function<void()> fn) {
        const int top = std::max(rowTop, listRect_.y);
        const int bottom = std::min(rowTop + rowH, listRect_.y + listRect_.h);
        if (bottom > top) button(Rect{listRect_.x + 8, top, listRect_.w - 16, bottom - top - 2}, std::move(fn), 10);
    }

    void primary(Rect r, const std::string& label, std::function<void()> fn) {
        roundRect(r, r.h / 2, kAccent);
        textIn(label, f_.bodyB, kWhite, r, Align::Center);
        button(r, std::move(fn), r.h / 2);
    }

    void disabledButton(Rect r, const std::string& label) {
        roundRect(r, r.h / 2, kLine);
        textIn(label, f_.bodyB, kMuted, r, Align::Center);
    }

    // Small outlined pill
    void pill(Rect r, const std::string& label, bool selected, bool enabled, std::function<void()> fn) {
        if (selected) {
            roundRect(r, r.h / 2, kAccent);
            textIn(label, f_.smallB, kWhite, r, Align::Center);
        } else {
            roundRect(r, r.h / 2, kLine);
            roundRect(Rect{r.x + 1, r.y + 1, r.w - 2, r.h - 2}, r.h / 2 - 1, kBg);
            textIn(label, f_.small, enabled ? kInk : kLine, r, Align::Center);
        }
        if (enabled) button(r, std::move(fn), r.h / 2);
    }

    void hline(int x1, int x2, int y, Color c) { fill(Rect{x1, y, x2 - x1, 1}, c); }

    void header(const std::string& title) {
        chevron(34, 50, true, kInk);
        button(Rect{4, 20, 60, 60}, [this] { navigateBack(); }, 30);
        textIn(title, f_.title, kInk, Rect{60, 22, kLogicalW - 120, 56}, Align::Center);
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

    // A big serif number with a small muted unit after it, centered or left aligned
    void bigNumber(const std::string& number, const std::string& unitText, TTF_Font* numFont, int x, int y,
                   bool centerInWidth, int width) {
        const int nw = textWidth(number, numFont);
        const int uw = unitText.empty() ? 0 : textWidth(unitText, f_.body) + 8;
        const int left = centerInWidth ? x + (width - nw - uw) / 2 : x;
        text(number, numFont, kInk, left, y);
        if (!unitText.empty()) {
            const int baseline = y + lineHeight(numFont) - lineHeight(f_.body) - 10;
            text(unitText, f_.body, kMuted, left + nw + 8, baseline);
        }
    }

    // Coloured dot with a label and value, used for protein / carbs / fat
    void legend(int x, int y, const std::string& label, const std::string& value, Color c) {
        circle(x + 4.0f, y + 10.0f, 4.0f, c);
        text(label, f_.small, kMuted, x + 14, y);
        text(value, f_.bodyB, kInk, x + 14, y + 18);
    }

    // Three-part bar showing protein, carbs and fat by calories
    void macroBar(Rect r, float proteinKcal, float carbKcal, float fatKcal) {
        const float total = proteinKcal + carbKcal + fatKcal;
        roundRect(r, r.h / 2, kLine);
        if (total <= 0) return;
        const int wFat = r.w;
        const int wCarb = static_cast<int>(r.w * (proteinKcal + carbKcal) / total);
        const int wPro = static_cast<int>(r.w * proteinKcal / total);
        if (fatKcal > 0) roundRect(Rect{r.x, r.y, std::max(wFat, r.h), r.h}, r.h / 2, kFatColor);
        if (carbKcal > 0) roundRect(Rect{r.x, r.y, std::max(wCarb, r.h), r.h}, r.h / 2, kCarb);
        if (proteinKcal > 0) roundRect(Rect{r.x, r.y, std::max(wPro, r.h), r.h}, r.h / 2, kAccent);
        // thin paper-coloured gaps between the parts
        if (proteinKcal > 0 && carbKcal + fatKcal > 0) fill(Rect{r.x + wPro - 1, r.y, 2, r.h}, kBg);
        if (carbKcal > 0 && fatKcal > 0) fill(Rect{r.x + wCarb - 1, r.y, 2, r.h}, kBg);
    }

    std::string pluralize(const std::string& word, bool plural) const {
        if (!plural || word.empty() || std::isdigit(static_cast<unsigned char>(word[0]))) return word;
        const char last = word.back();
        if (last == 's' || (word.size() > 1 && word.substr(word.size() - 2) == "ch") ||
            (word.size() > 1 && word.substr(word.size() - 2) == "sh")) return word + "es";
        return word + "s";
    }

    // Button label and the word after the number, for a unit and the chosen food
    std::string unitLabel(const FoodRecord& food, int unit) const {
        return unit == kServingUnit ? std::string(food.servingName) : std::string(kUnits[unit].label);
    }

    std::string unitWord(const FoodRecord& food, int unit, bool plural) const {
        if (unit == kServingUnit) return pluralize(food.servingName, plural);
        return plural ? kUnits[unit].many : kUnits[unit].one;
    }

    // ---------- Diary screen ----------

    void drawDiary() {
        const int W = kLogicalW;
        const bool isToday = viewDate_ == todayString();

        // Header: date with previous / next arrows
        chevron(34, 50, true, kInk);
        button(Rect{4, 20, 60, 60}, [this] { shiftView(-1); }, 30);
        chevron(W - 34, 50, false, isToday ? kLine : kInk);
        if (!isToday) button(Rect{W - 64, 20, 60, 60}, [this] { shiftView(1); }, 30);
        textIn(isToday ? "Today" : viewDate_, f_.title, kInk, Rect{60, 22, W - 120, 56}, Align::Center);

        // Calories: one big number, a hairline of progress, what is left
        const DayTotals totals = tracker_.totalsForDate(viewDate_);
        const float kcal = amountAt(totals, kcalIdx_);
        const int goal = static_cast<int>(tracker_.calorieGoal);
        const bool over = goal > 0 && kcal > goal;
        bigNumber(std::to_string(static_cast<int>(std::lround(kcal))), "/ " + std::to_string(goal) + " kcal",
                  f_.huge, 24, 80, false, 0);

        const float ratio = goal > 0 ? std::min(1.0f, kcal / goal) : 0.0f;
        const Rect track{24, 160, W - 48, 4};
        roundRect(track, 2, kLine);
        if (ratio > 0) roundRect(Rect{track.x, track.y, std::max(4, static_cast<int>(track.w * ratio)), track.h}, 2,
                                 over ? kWarn : kAccent);
        const int left = static_cast<int>(std::lround(std::abs(goal - kcal)));
        text(std::to_string(left) + (over ? " kcal over your goal" : " kcal left"), f_.small,
             over ? kWarn : kMuted, 24, 172);

        // Macros
        const float pro = amountAt(totals, protIdx_);
        const float carb = amountAt(totals, carbIdx_);
        const float fat = amountAt(totals, fatIdx_);
        macroBar(Rect{24, 212, W - 48, 8}, pro * 4, carb * 4, fat * 9);
        legend(24, 232, "Protein", amountText(pro, "g"), kAccent);
        legend(144, 232, "Carbs", amountText(carb, "g"), kCarb);
        legend(264, 232, "Fat", amountText(fat, "g"), kFatColor);

        // Tap the summary to see every nutrient
        text("All nutrients  >", f_.smallB, kAccent, W - 24, 272, Align::Right);
        button(Rect{0, 196, W, 100}, [this] { openNutrients(); }, 0);
        hline(24, W - 24, 304, kLine);

        // Entries for the day
        const int listTop = 308;
        const int listBottom = kBtnY - 10;
        const int rowH = 66;
        listRect_ = Rect{0, listTop, W, listBottom - listTop};

        const std::vector<std::size_t> idxs = tracker_.entriesForDate(viewDate_);
        maxScroll_ = std::max(0, static_cast<int>(idxs.size()) * rowH - listRect_.h);
        scroll_ = clampScroll(scroll_);

        setClip(listRect_);
        if (idxs.empty()) {
            textIn("Nothing logged yet", f_.title, kMuted, Rect{0, listTop + 30, W, 40}, Align::Center);
            textIn("Add your first meal below", f_.small, kMuted, Rect{0, listTop + 70, W, 24}, Align::Center);
        }
        for (std::size_t n = 0; n < idxs.size(); ++n) {
            const int entryIndex = static_cast<int>(idxs[n]);
            const DiaryEntry& e = tracker_.entries()[idxs[n]];
            const FoodRecord* food = Tracker::findFood(e.food);
            const int rowTop = listTop + static_cast<int>(n) * rowH - scroll_;
            if (rowTop + rowH <= listTop || rowTop >= listBottom) continue;

            text(fit(e.food, f_.body, W - 130), f_.body, kInk, 24, rowTop + 10);
            if (pendingDelete_ == entryIndex) {
                text("Tap again to remove", f_.small, kWarn, 24, rowTop + 36);
            } else {
                text(amountText(e.grams, "g"), f_.small, kMuted, 24, rowTop + 36);
            }
            const float entryKcal = food ? food->per100g[kcalIdx_] * e.grams / 100.0f : 0.0f;
            text(std::to_string(static_cast<int>(std::lround(entryKcal))), f_.title, kInk, W - 24, rowTop + 8, Align::Right);
            text("kcal", f_.small, kMuted, W - 24, rowTop + 36, Align::Right);
            hline(24, W - 24, rowTop + rowH - 1, kLine);
            rowButton(rowTop, rowH, [this, entryIndex] { onEntryTap(entryIndex); });
        }
        clearClip();

        // Floating add button
        const Rect add{20, kBtnY, W - 40, kBtnH};
        primary(add, "Add food", [this] { openSearch(); });
        plusIcon(add.x + add.w / 2.0f - 62, add.y + add.h / 2.0f, 7, kWhite);
    }

    // ---------- Add food screen ----------

    void drawSearch() {
        header("Add food");
        if (chosen_ < 0) drawSearchPick();
        else drawAmountEntry();
    }

    void drawSearchPick() {
        const int W = kLogicalW;

        // Search field: just a line, with a caret
        const Rect field{24, 84, W - 48, 48};
        const std::string placeholder = "Search " + std::to_string(kFoodCount) + " foods";
        if (query_.empty()) {
            textIn(placeholder, f_.title, kLine, field);
            fill(Rect{field.x, field.y + 10, 2, 28}, kAccent);
        } else {
            const std::string shown = fit(query_, f_.title, field.w - 8);
            textIn(shown, f_.title, kInk, field);
            fill(Rect{field.x + textWidth(shown, f_.title) + 3, field.y + 10, 2, 28}, kAccent);
        }
        fill(Rect{24, 134, W - 48, 2}, query_.empty() ? kLine : kInk);

        // Region filter: pills, drag sideways to scroll
        chipRect_ = Rect{0, 146, W, 42};
        setClip(chipRect_);
        int x = 24 - chipScroll_;
        for (int i = 0; i < kRegionCount; ++i) {
            const std::string label = i == 0 ? "All" : kRegions[i];
            const int w = textWidth(label, f_.small) + 28;
            pill(Rect{x, 150, w, 34}, label, i == region_, true, [this, i] { setRegion(i); });
            x += w + 8;
        }
        maxChipScroll_ = std::max(0, x + chipScroll_ + 16 - W);
        chipScroll_ = std::min(chipScroll_, maxChipScroll_);
        clearClip();

        const int listTop = 196;
        const int rowH = 66;
        listRect_ = Rect{0, listTop, W, kLogicalH - listTop};
        maxScroll_ = std::max(0, static_cast<int>(results_.size()) * rowH - listRect_.h);
        scroll_ = clampScroll(scroll_);

        setClip(listRect_);
        if (results_.empty()) {
            textIn("No matches", f_.title, kMuted, Rect{0, listTop + 20, W, 50}, Align::Center);
        }
        for (std::size_t n = 0; n < results_.size(); ++n) {
            const std::size_t foodIndex = results_[n];
            const FoodRecord& food = kFoods[foodIndex];
            const int rowTop = listTop + static_cast<int>(n) * rowH - scroll_;
            if (rowTop + rowH <= listTop || rowTop >= kLogicalH) continue;

            text(fit(food.name, f_.body, W - 130), f_.body, kInk, 24, rowTop + 10);
            std::string detail = food.region > 0 ? kRegions[food.region] : "USDA";
            if (food.estimate) detail += "  ·  estimate";
            text(fit(detail, f_.small, W - 130), f_.small, kMuted, 24, rowTop + 36);
            const int kcal = static_cast<int>(std::lround(food.per100g[kcalIdx_]));
            text(std::to_string(kcal), f_.title, kInk, W - 24, rowTop + 8, Align::Right);
            text("kcal / 100 g", f_.small, kMuted, W - 24, rowTop + 36, Align::Right);
            hline(24, W - 24, rowTop + rowH - 1, kLine);
            rowButton(rowTop, rowH, [this, foodIndex] { chooseFood(foodIndex); });
        }
        clearClip();
    }

    void drawAmountEntry() {
        const int W = kLogicalW;
        const FoodRecord& food = kFoods[chosen_];
        const float g = gramsEntered();
        const float amount = amountValue();

        textIn(fit(food.name, f_.title, W - 40), f_.title, kInk, Rect{20, 76, W - 40, 34}, Align::Center);
        std::string sub = food.region > 0 ? kRegions[food.region] : "USDA";
        if (food.estimate) sub += "  ·  estimate";
        textIn(sub, f_.small, kMuted, Rect{20, 110, W - 40, 20}, Align::Center);

        // The amount, big, with its unit
        const std::string number = amount_.empty() ? std::string("0") : amount_;
        bigNumber(number, unitWord(food, unit_, amount != 1.0f), f_.huge, 0, 130, true, W);

        std::string caption;
        const float medium = gramsPerUnit(food, 6);
        if (unit_ != 0) caption = amountText(g, "g");
        else if (medium > 0 && g > 0) {
            char buf[64];
            std::snprintf(buf, sizeof buf, "about %.1f medium bowl", g / medium);
            caption = buf;
        }
        textIn(caption, f_.small, kMuted, Rect{0, 206, W, 22}, Align::Center);

        // Units that work for this food, drag sideways for more
        chipRect_ = Rect{0, 236, W, 42};
        setClip(chipRect_);
        int x = 24 - chipScroll_;
        for (int i = 0; i < kUnitCount; ++i) {
            if (gramsPerUnit(food, i) <= 0) continue;
            const std::string label = unitLabel(food, i);
            const int w = std::max(56, textWidth(label, f_.small) + 28);
            pill(Rect{x, 240, w, 34}, label, i == unit_, true, [this, i] { setUnit(i); });
            x += w + 8;
        }
        maxChipScroll_ = std::max(0, x + chipScroll_ + 16 - W);
        chipScroll_ = std::min(chipScroll_, maxChipScroll_);
        clearClip();

        // Quick amounts
        const char* const* quick = quickAmounts(unit_);
        for (int i = 0; i < 4; ++i) {
            const Rect r{24 + i * 90, 288, 82, 34};
            const std::string value = quick[i];
            pill(r, value, false, true, [this, value] { amount_ = value; freshAmount_ = true; });
        }

        // Number pad: just numerals
        const char* keys[4][3] = {
            {"1", "2", "3"},
            {"4", "5", "6"},
            {"7", "8", "9"},
            {".", "0", "<"},
        };
        for (int row = 0; row < 4; ++row) {
            for (int col = 0; col < 3; ++col) {
                const Rect r{24 + col * 120, 332 + row * 56, 112, 52};
                const std::string key = keys[row][col];
                if (key == "<") {
                    // backspace arrow
                    const float cx = r.x + r.w / 2.0f, cy = r.y + r.h / 2.0f;
                    thickLine(cx - 12, cy, cx + 12, cy, 2.5f, kMuted);
                    thickLine(cx - 12, cy, cx - 4, cy - 7, 2.5f, kMuted);
                    thickLine(cx - 12, cy, cx - 4, cy + 7, 2.5f, kMuted);
                    button(r, [this] {
                        freshAmount_ = false;
                        if (!amount_.empty()) amount_.pop_back();
                    }, 16);
                } else {
                    textIn(key, f_.big, kInk, r, Align::Center);
                    button(r, [this, key] { appendAmountKey(key); }, 16);
                }
            }
        }

        // Result for this amount
        hline(24, W - 24, 566, kLine);
        const float kcal = food.per100g[kcalIdx_] * g / 100.0f;
        bigNumber(std::to_string(static_cast<int>(std::lround(kcal))), "kcal", f_.big, 24, 578, false, 0);
        const auto macro = [&](int idx) {
            if (idx < 0 || food.per100g[idx] < 0) return std::string("-");
            return amountText(food.per100g[idx] * g / 100.0f, "g");
        };
        legend(24, 636, "Protein", macro(protIdx_), kAccent);
        legend(144, 636, "Carbs", macro(carbIdx_), kCarb);
        legend(264, 636, "Fat", macro(fatIdx_), kFatColor);

        const Rect add{20, kBtnY, W - 40, kBtnH};
        if (g > 0) primary(add, "Add to diary", [this] { addChosen(); });
        else disabledButton(add, "Add to diary");
    }

    // ---------- Nutrients screen ----------

    void drawNutrients() {
        const int W = kLogicalW;
        header("Nutrients");

        const bool isToday = viewDate_ == todayString();
        textIn(std::string(isToday ? "Today" : viewDate_) + "  ·  bars show % of daily value", f_.small, kMuted,
               Rect{0, 78, W, 24}, Align::Center);

        const DayTotals totals = tracker_.totalsForDate(viewDate_);
        const std::size_t count = tracker_.entriesForDate(viewDate_).size();

        const int listTop = 112;
        const int rowH = 62;
        listRect_ = Rect{0, listTop, W, kLogicalH - listTop};
        maxScroll_ = std::max(0, static_cast<int>(kNutrientCount) * rowH - listRect_.h + 8);
        scroll_ = clampScroll(scroll_);

        setClip(listRect_);
        for (std::size_t n = 0; n < kNutrientCount; ++n) {
            const int rowTop = listTop + static_cast<int>(n) * rowH - scroll_;
            if (rowTop + rowH <= listTop || rowTop >= kLogicalH) continue;

            text(kNutrients[n].label, f_.body, kInk, 24, rowTop + 8);
            if (totals.known[n] == 0) {
                text("no data", f_.small, kMuted, W - 24, rowTop + 10, Align::Right);
                continue;
            }
            std::string value = amountText(totals.amount[n], kNutrients[n].unit);
            if (static_cast<std::size_t>(totals.known[n]) < count) value += " *";
            text(value, f_.bodyB, kInk, W - 24, rowTop + 8, Align::Right);

            const DailyValue* dv = dailyValueFor(kNutrients[n].key);
            if (dv && dv->amount > 0) {
                const float ratio = totals.amount[n] / dv->amount;
                const bool warn = dv->limit && ratio > 1.0f;
                bar(Rect{24, rowTop + 42, W - 48 - 56, 4}, ratio, warn ? kWarn : kAccent);
                char pct[16];
                std::snprintf(pct, sizeof pct, "%d%%", static_cast<int>(std::lround(ratio * 100.0f)));
                text(pct, f_.small, warn ? kWarn : kMuted, W - 24, rowTop + 34, Align::Right);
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

    // Smooth scrolling and text cache
    struct CachedText { SDL_Texture* tex; int w, h; };
    std::unordered_map<std::string, CachedText> textCache_;
    float flingV_ = 0.0f;
    int lastMoveY_ = 0;
    Uint32 lastMoveT_ = 0;
    Uint32 lastTick_ = 0;

    int pendingDelete_ = -1;

    // Add food screen
    std::string query_;
    int region_ = 0;                // 0 = all, otherwise an index into kRegions
    std::vector<std::size_t> results_;
    int chosen_ = -1;               // index into kFoods, -1 = picking
    std::string amount_ = "100";    // typed number, in the unit below
    int unit_ = 0;                  // index into kUnits (0 = grams)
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
    fonts.title = openFont(22, scale, FontKind::Serif);
    fonts.body = openFont(18, scale, FontKind::Sans);
    fonts.bodyB = openFont(18, scale, FontKind::SansBold);
    fonts.small = openFont(14, scale, FontKind::Sans);
    fonts.smallB = openFont(14, scale, FontKind::SansBold);
    fonts.big = openFont(34, scale, FontKind::Serif);
    fonts.huge = openFont(56, scale, FontKind::Serif);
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
    const auto handle = [&](const SDL_Event& e) {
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
    };

    SDL_Event e;
    while (running) {
        // Sleep until something happens, except while a flick is still gliding
        const bool got = app.animating() ? SDL_WaitEventTimeout(&e, 8) != 0 : SDL_WaitEvent(&e) != 0;
        if (got) {
            handle(e);
            // Handle everything that piled up, then draw once
            while (running && SDL_PollEvent(&e)) handle(e);
        }
        if (!running) break;
        app.tick();
        app.draw();
        SDL_RenderPresent(ren);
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
