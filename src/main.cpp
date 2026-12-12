// Food Tracker: minimal touch UI built on SDL2 + SDL_ttf.
// Two features only: a food diary with calories, and a per-day nutrient view.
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

struct Color { Uint8 r, g, b; };
constexpr Color kBg    {255, 255, 255};
constexpr Color kInk   { 17,  17,  17};
constexpr Color kMuted {125, 125, 125};
constexpr Color kLine  {226, 226, 226};
constexpr Color kWhite {255, 255, 255};

struct Rect {
    int x, y, w, h;
    bool has(int px, int py) const {
        return px >= x && px < x + w && py >= y && py < y + h;
    }
};

enum class Align { Left, Center, Right };
enum class Screen { Diary, Search, Nutrients };

struct Fonts {
    TTF_Font* title = nullptr;
    TTF_Font* body = nullptr;
    TTF_Font* small = nullptr;
    TTF_Font* big = nullptr;
};

struct Button {
    Rect r;
    std::function<void()> onTap;
};

// Open a font at a size scaled to the device, so text stays sharp.
TTF_Font* openFont(int basePt, float scale) {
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
        if (TTF_Font* f = TTF_OpenFont(path, pt)) return f;
    }
    return nullptr;
}

int nutrientIndex(const char* key) {
    for (std::size_t i = 0; i < kNutrientCount; ++i) {
        if (std::strcmp(kNutrients[i].key, key) == 0) return static_cast<int>(i);
    }
    return -1;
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
    }

    // ---------- Frame ----------

    void draw() {
        buttons_.clear();
        listRect_ = Rect{0, 0, 0, 0};
        maxScroll_ = 0;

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
    // Coordinates from SDL are in window pixels; they are converted to logical units here.

    void pointerDown(int px, int py) {
        const Rect p = toLogical(px, py);
        pressed_ = true;
        dragging_ = false;
        pressX_ = p.x;
        pressY_ = p.y;
        pressScroll_ = scroll_;
        pressInList_ = listRect_.has(p.x, p.y);
    }

    void pointerMove(int px, int py) {
        if (!pressed_) return;
        const Rect p = toLogical(px, py);
        const int dx = p.x - pressX_;
        const int dy = p.y - pressY_;
        if (!dragging_ && (std::abs(dx) > 8 || std::abs(dy) > 8)) dragging_ = true;
        if (dragging_ && pressInList_) {
            scroll_ = clampScroll(pressScroll_ - dy);
        }
    }

    void pointerUp(int px, int py) {
        const bool wasTap = pressed_ && !dragging_;
        pressed_ = false;
        if (!wasTap) return;
        const Rect p = toLogical(px, py);
        // Later-drawn buttons are on top, so search from the end
        for (auto it = buttons_.rbegin(); it != buttons_.rend(); ++it) {
            if (it->r.has(p.x, p.y)) {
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
            results_ = Tracker::search(query_);
            scroll_ = 0;
        } else {
            appendAmountKey(text);
        }
    }

    void key(SDL_Keycode k) {
        if (k == SDLK_BACKSPACE) {
            if (screen_ == Screen::Search && chosen_ < 0) {
                popUtf8(query_);
                results_ = Tracker::search(query_);
                scroll_ = 0;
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

    void openSearch() {
        screen_ = Screen::Search;
        query_.clear();
        results_ = Tracker::search("");
        chosen_ = -1;
        scroll_ = 0;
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

    // ---------- Coordinates ----------

    // SDL already converts mouse and touch positions into the 400 x 860 layout
    // space when SDL_RenderSetLogicalSize is used, so nothing to convert here.
    Rect toLogical(int px, int py) const {
        return Rect{px, py, 0, 0};
    }

    // ---------- Drawing primitives ----------

    void setColor(Color c) { SDL_SetRenderDrawColor(ren_, c.r, c.g, c.b, 255); }

    void fill(Rect r, Color c) {
        setColor(c);
        SDL_Rect s{r.x, r.y, r.w, r.h};
        SDL_RenderFillRect(ren_, &s);
    }

    void frame(Rect r, Color c) {
        setColor(c);
        SDL_Rect s{r.x, r.y, r.w, r.h};
        SDL_RenderDrawRect(ren_, &s);
    }

    void hline(int x1, int x2, int y, Color c) {
        setColor(c);
        SDL_RenderDrawLine(ren_, x1, y, x2, y);
    }

    void setClip(Rect r) {
        SDL_Rect s{r.x, r.y, r.w, r.h};
        SDL_RenderSetClipRect(ren_, &s);
    }

    void clearClip() { SDL_RenderSetClipRect(ren_, nullptr); }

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
        fill(r, kInk);
        textIn(label, f_.body, kWhite, r, Align::Center);
        button(r, std::move(fn));
    }

    void secondary(Rect r, const std::string& label, std::function<void()> fn) {
        frame(r, kLine);
        textIn(label, f_.body, kInk, r, Align::Center);
        button(r, std::move(fn));
    }

    void backButton() {
        Rect r{8, 22, 56, 56};
        textIn("<", f_.title, kInk, r, Align::Center);
        button(r, [this] { navigateBack(); });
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

    // ---------- Diary screen ----------

    void drawDiary() {
        const int W = kLogicalW;
        const bool isToday = viewDate_ == todayString();

        // Header: date with previous / next arrows
        Rect prev{8, 22, 56, 56};
        Rect next{W - 64, 22, 56, 56};
        textIn("<", f_.title, kInk, prev, Align::Center);
        button(prev, [this] { shiftView(-1); });
        textIn(">", f_.title, isToday ? kLine : kInk, next, Align::Center);
        if (!isToday) button(next, [this] { shiftView(1); });
        textIn(isToday ? "Today" : viewDate_, f_.title, kInk, Rect{0, 22, W, 56}, Align::Center);

        // Calories
        const DayTotals totals = tracker_.totalsForDate(viewDate_);
        const float kcal = amountAt(totals, kcalIdx_);
        const int goal = static_cast<int>(tracker_.calorieGoal);
        text(std::to_string(static_cast<int>(std::lround(kcal))), f_.big, kInk, 24, 92);
        text("kcal of " + std::to_string(goal) + " goal", f_.small, kMuted, 24, 140);

        const float ratio = goal > 0 ? std::min(1.0f, kcal / goal) : 0.0f;
        fill(Rect{24, 170, W - 48, 4}, kLine);
        fill(Rect{24, 170, static_cast<int>((W - 48) * ratio), 4}, kInk);

        // Macros
        const std::string macros =
            "Protein " + amountText(amountAt(totals, protIdx_), "g") + "   " +
            "Carbs " + amountText(amountAt(totals, carbIdx_), "g") + "   " +
            "Fat " + amountText(amountAt(totals, fatIdx_), "g");
        text(macros, f_.small, kMuted, 24, 190);
        hline(24, W - 24, 218, kLine);

        // Entries for the day
        const int listTop = 224;
        const int listBottom = kBtnY - 12;
        const int rowH = 66;
        listRect_ = Rect{0, listTop, W, listBottom - listTop};

        const std::vector<std::size_t> idxs = tracker_.entriesForDate(viewDate_);
        maxScroll_ = std::max(0, static_cast<int>(idxs.size()) * rowH - listRect_.h);
        scroll_ = clampScroll(scroll_);

        setClip(listRect_);
        if (idxs.empty()) {
            textIn("Nothing logged yet", f_.small, kMuted, listRect_, Align::Center);
        }
        for (std::size_t n = 0; n < idxs.size(); ++n) {
            const int entryIndex = static_cast<int>(idxs[n]);
            const DiaryEntry& e = tracker_.entries()[idxs[n]];
            const FoodRecord* food = Tracker::findFood(e.food);
            const int rowTop = listTop + static_cast<int>(n) * rowH - scroll_;
            if (rowTop + rowH <= listTop || rowTop >= listBottom) continue;

            const std::string nameText = fit(e.food, f_.body, W - 48);
            text(nameText, f_.body, kInk, 24, rowTop + 12);

            if (pendingDelete_ == entryIndex) {
                text("Tap again to remove", f_.small, kMuted, 24, rowTop + 38);
            } else {
                const float entryKcal = food ? food->per100g[kcalIdx_] * e.grams / 100.0f : 0.0f;
                text(amountText(e.grams, "g") + "  ·  " +
                         std::to_string(static_cast<int>(std::lround(entryKcal))) + " kcal",
                     f_.small, kMuted, 24, rowTop + 38);
            }
            hline(24, W - 24, rowTop + rowH - 1, kLine);
            rowButton(rowTop, rowH, [this, entryIndex] { onEntryTap(entryIndex); });
        }
        clearClip();

        // Bottom buttons
        primary(Rect{16, kBtnY, 232, kBtnH}, "Add food", [this] { openSearch(); });
        secondary(Rect{256, kBtnY, 128, kBtnH}, "Nutrients", [this] { openNutrients(); });
    }

    // ---------- Add food screen ----------

    void drawSearch() {
        const int W = kLogicalW;
        backButton();
        textIn("Add food", f_.title, kInk, Rect{0, 22, W, 56}, Align::Center);

        if (chosen_ < 0) drawSearchPick();
        else drawAmountEntry();
    }

    void drawSearchPick() {
        const int W = kLogicalW;
        Rect box{16, 92, W - 32, 52};
        frame(box, kLine);
        Rect inside{box.x + 14, box.y, box.w - 28, box.h};
        if (query_.empty()) textIn("Search foods", f_.body, kMuted, inside);
        else textIn(query_, f_.body, kInk, inside);

        const int listTop = 160;
        const int rowH = 66;
        listRect_ = Rect{0, listTop, W, kLogicalH - listTop};
        maxScroll_ = std::max(0, static_cast<int>(results_.size()) * rowH - listRect_.h);
        scroll_ = clampScroll(scroll_);

        setClip(listRect_);
        if (results_.empty() && !query_.empty()) {
            textIn("No matches", f_.small, kMuted, listRect_, Align::Center);
        }
        for (std::size_t n = 0; n < results_.size(); ++n) {
            const std::size_t foodIndex = results_[n];
            const FoodRecord& food = kFoods[foodIndex];
            const int rowTop = listTop + static_cast<int>(n) * rowH - scroll_;
            if (rowTop + rowH <= listTop || rowTop >= kLogicalH) continue;

            text(fit(food.name, f_.body, W - 48), f_.body, kInk, 24, rowTop + 10);
            const int kcal = static_cast<int>(std::lround(food.per100g[kcalIdx_]));
            std::string detail = std::to_string(kcal) + " kcal per 100 g";
            if (food.estimate) detail += "  ·  estimate";
            text(detail, f_.small, kMuted, 24, rowTop + 38);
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

        textIn(fit(food.name, f_.body, W - 32), f_.body, kInk, Rect{16, 84, W - 32, 32}, Align::Center);
        if (food.estimate) {
            textIn("Estimated from USDA ingredients", f_.small, kMuted, Rect{16, 112, W - 32, 20}, Align::Center);
        }

        // Amount being typed, in grams or bowls
        const std::string unitWord = unit_ == 0 ? " g" : (amount == 1.0f ? " bowl" : " bowls");
        textIn((amount_.empty() ? std::string("0") : amount_) + unitWord, f_.big, kInk,
               Rect{0, 134, W, 60}, Align::Center);

        // Caption: what the amount means in the other unit
        std::string caption;
        if (unit_ > 0) {
            const BowlSize& b = kBowls[unit_ - 1];
            caption = amountText(g, "g") + "  ·  " + b.label + " bowl (" +
                      std::to_string(static_cast<int>(b.ml)) + " ml)";
        } else if (bowlGrams(food, kBowls[1].ml) > 0 && g > 0) {
            char buf[64];
            std::snprintf(buf, sizeof buf, "about %.1f medium bowl (200 ml)", g / bowlGrams(food, kBowls[1].ml));
            caption = buf;
        } else if (bowlGrams(food, kBowls[1].ml) <= 0) {
            caption = "No bowl size for this food";
        }
        textIn(caption, f_.small, kMuted, Rect{0, 194, W, 22}, Align::Center);

        // Unit selector: grams or a bowl size
        const char* unitLabels[4] = {"Grams", "Small", "Medium", "Large"};
        for (int i = 0; i < 4; ++i) {
            Rect r{16 + i * 94, 222, 86, 40};
            const bool available = i == 0 || bowlGrams(food, kBowls[i - 1].ml) > 0;
            const bool selected = i == unit_;
            if (selected) {
                fill(r, kInk);
                textIn(unitLabels[i], f_.small, kWhite, r, Align::Center);
            } else {
                frame(r, kLine);
                textIn(unitLabels[i], f_.small, available ? kInk : kLine, r, Align::Center);
            }
            if (available) button(r, [this, i] { setUnit(i); });
        }

        // Quick amounts
        const char* quickGrams[] = {"50", "100", "150", "200"};
        const char* quickBowls[] = {"0.5", "1", "1.5", "2"};
        for (int i = 0; i < 4; ++i) {
            Rect r{16 + i * 94, 274, 86, 40};
            frame(r, kLine);
            const std::string value = unit_ == 0 ? quickGrams[i] : quickBowls[i];
            textIn(value, f_.small, kInk, r, Align::Center);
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
                Rect r{16 + col * 125, 326 + row * 56, 117, 52};
                const std::string key = keys[row][col];
                frame(r, kLine);
                textIn(key, f_.body, kInk, r, Align::Center);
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
        const float kcal = food.per100g[kcalIdx_] * g / 100.0f;
        textIn(std::to_string(static_cast<int>(std::lround(kcal))) + " kcal", f_.title, kInk,
               Rect{0, 560, W, 40}, Align::Center);
        const auto macro = [&](int idx) {
            if (idx < 0 || food.per100g[idx] < 0) return std::string("-");
            return amountText(food.per100g[idx] * g / 100.0f, "g");
        };
        const std::string macros =
            "Protein " + macro(protIdx_) + "   Carbs " + macro(carbIdx_) + "   Fat " + macro(fatIdx_);
        textIn(macros, f_.small, kMuted, Rect{0, 604, W, 24}, Align::Center);

        // Buttons
        secondary(Rect{16, kBtnY, 128, kBtnH}, "Cancel", [this] { navigateBack(); });
        if (g > 0) {
            primary(Rect{152, kBtnY, 232, kBtnH}, "Add to diary", [this] { addChosen(); });
        } else {
            fill(Rect{152, kBtnY, 232, kBtnH}, kLine);
            textIn("Add to diary", f_.body, kMuted, Rect{152, kBtnY, 232, kBtnH}, Align::Center);
        }
    }

    // ---------- Nutrients screen ----------

    void drawNutrients() {
        const int W = kLogicalW;
        backButton();
        textIn("Nutrients", f_.title, kInk, Rect{0, 22, W, 56}, Align::Center);

        const bool isToday = viewDate_ == todayString();
        textIn(isToday ? "Today" : viewDate_, f_.small, kMuted, Rect{0, 80, W, 20}, Align::Center);
        textIn("* some foods have no data for this nutrient", f_.small, kMuted,
               Rect{0, 100, W, 20}, Align::Center);

        const DayTotals totals = tracker_.totalsForDate(viewDate_);
        const std::size_t count = tracker_.entriesForDate(viewDate_).size();

        const int listTop = 132;
        const int rowH = 50;
        listRect_ = Rect{0, listTop, W, kLogicalH - listTop};
        maxScroll_ = std::max(0, static_cast<int>(kNutrientCount) * rowH - listRect_.h);
        scroll_ = clampScroll(scroll_);

        setClip(listRect_);
        for (std::size_t n = 0; n < kNutrientCount; ++n) {
            const int rowTop = listTop + static_cast<int>(n) * rowH - scroll_;
            if (rowTop + rowH <= listTop || rowTop >= kLogicalH) continue;

            textIn(kNutrients[n].label, f_.body, kInk, Rect{24, rowTop, 200, rowH});
            if (totals.known[n] == 0) {
                textIn("no data", f_.small, kMuted, Rect{W - 150, rowTop, 126, rowH}, Align::Right);
            } else {
                std::string value = amountText(totals.amount[n], kNutrients[n].unit);
                if (static_cast<std::size_t>(totals.known[n]) < count) value += " *";
                textIn(value, f_.body, kInk, Rect{W - 224, rowTop, 200, rowH}, Align::Right);
            }
            hline(24, W - 24, rowTop + rowH - 1, kLine);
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

    // Scrolling (one list is visible at a time)
    int scroll_ = 0;
    int maxScroll_ = 0;
    Rect listRect_{0, 0, 0, 0};
    bool pressed_ = false;
    bool dragging_ = false;
    bool pressInList_ = false;
    int pressX_ = 0, pressY_ = 0, pressScroll_ = 0;

    std::vector<Button> buttons_;

    int pendingDelete_ = -1;

    // Add food screen
    std::string query_;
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

    SDL_Window* win = SDL_CreateWindow("Food Tracker", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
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
    fonts.title = openFont(24, scale);
    fonts.body = openFont(19, scale);
    fonts.small = openFont(15, scale);
    fonts.big = openFont(38, scale);
    if (!fonts.title || !fonts.body || !fonts.small || !fonts.big) {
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
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    TTF_Quit();
    SDL_Quit();
    return 0;
}
