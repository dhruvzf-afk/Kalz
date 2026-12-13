# Kalz

A minimal C++ / SDL2 app for Android (and desktop, for testing) with two features:

1. **Food diary**: add foods by name, enter grams, see calories for the day against a goal.
2. **Nutrients**: tap "Nutrients" to see the day's totals for each nutrient (cholesterol, sugars, potassium, sodium, vitamins, and more).

## Files

| File | What it does |
|---|---|
| `src/food_data.h` | Food and nutrient data (889 foods, per 100 g, with bowl densities). Generated. |
| `src/core.h`, `src/core.cpp` | Food search, diary, daily totals, saving. No SDL. |
| `src/main.cpp` | The screens and touch handling (SDL2 + SDL_ttf). |
| `tools/build_food_data.py` | Rebuilds `food_data.h` from USDA Foundation, SR Legacy and FNDDS CSVs plus `tools/indian_recipes.json`. |
| `tools/indian_recipes.json` | 197 home-style dishes and packaged products (fast food and street food, Sindhi, Gujarati, Rajasthani, Maharashtrian, North Indian, South Indian, Bengali, Goan), computed from USDA ingredients (marked "estimate"). | |
| `tests/test_core.cpp` | Tests for the core logic. |

The diary is saved as `diary.txt` in the app's private storage folder.

## Building

**Tests (any PC with g++):**

    g++ -std=c++17 -Wall -Wextra -O2 tests/test_core.cpp src/core.cpp -o test_core
    ./test_core

**App on desktop (needs SDL2 and SDL2_ttf installed):**

    g++ -std=c++17 -Wall -Wextra -O2 src/*.cpp -lSDL2 -lSDL2_ttf -o food_tracker

**Android (Cxxdroid):** add all `.cpp` files from `src/` to the project, and link SDL2 and SDL2_ttf the same way your other SDL2 projects do.

## Getting the APK

Every push to `main` builds `Kalz.apk` on GitHub (Actions tab, "Build APK"). Open the repo's **Releases** page on your phone, download `Kalz.apk` from "Kalz (latest build)", and install it (Android will ask you to allow installs from this source). The APK is debug-signed, which is fine for personal use.

## Fonts

The app looks for a system font (Roboto or Noto on Android). If none is found, put any `.ttf` file in the app's folder and name it `font.ttf`.

## Notes

- Values with no data show as "no data" (not zero). Vitamins D, A and B12 are often missing for plant foods.
- Indian dishes marked "estimate" are calculated from USDA ingredients, not lab measured. Bowl sizes follow ICMR-NIN katori sizes (small 155 ml, medium 200 ml, large 360 ml); grams per bowl come from each food's density.
- The calorie goal is 2000 kcal by default. It is stored in `diary.txt` as the `G` line, so it can be edited there until a settings screen is added.

- Recipe notes: methi leaves are approximated with spinach, urad dal with moong dal, rohu/pomfret with tilapia, and paneer with mozzarella. All such dishes are marked "estimate" in the app.

Fonts: Inter and Source Serif 4 (both SIL Open Font License) are downloaded by the build workflow and bundled in the APK. If a download fails, the app falls back to the phone's system font.
Measuring units: grams, ounces, teaspoon, tablespoon, cup, small/medium/large bowl, glass and ml. Volume units need a food density and are greyed out when it is unknown.

Protein products (Amul, MuscleBlaze, Avvatar, Myprotein, Optimum Nutrition) use the numbers printed on the label or the maker's page, per serving. Carbs, fat and the rest are left blank where I could not confirm them, and the generic whey entries are typical values. All of them are marked "estimate".
Servings: foods with a natural piece (an egg, a roti, a scoop, a roll) get an extra "serving" unit.
Speed: rendered text is cached and the list keeps gliding after a flick.
