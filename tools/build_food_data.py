#!/usr/bin/env python3
"""
Builds src/food_data.h for Kalz from public-domain USDA FoodData Central files
plus home-style Indian recipes estimated from USDA ingredients.

Inputs (unzipped USDA CSV folders):
  --foundation  FoodData_Central_foundation_food_csv_*
  --sr          FoodData_Central_sr_legacy_food_csv_2018-04
  --fndds       FoodData_Central_survey_food_csv_2024-10-31
  --recipes     tools/indian_recipes.json
  --out         src/food_data.h

Run:  python3 -I tools/build_food_data.py --foundation DIR --sr DIR --fndds DIR \
          --recipes tools/indian_recipes.json --out src/food_data.h

All nutrient amounts are per 100 g. Missing values are written as -1.
gramsPerMl is the food's density, used to turn bowls (ml) into grams; -1 = unknown.
"""
import argparse
import csv
import json
import re
import statistics
import sys

# (USDA nutrient id(s), C++ key, label, unit). Ids separated by "|" are tried in order.
NUTRIENTS = [
    ("1008|2047", "KCAL",       "Energy",            "kcal"),
    ("1003",      "PROTEIN",    "Protein",           "g"),
    ("1004",      "FAT",        "Fat",               "g"),
    ("1258",      "SAT_FAT",    "Saturated fat",     "g"),
    ("1005",      "CARBS",      "Carbohydrates",     "g"),
    ("1063|2000", "SUGAR",      "Sugars",            "g"),
    ("1079",      "FIBER",      "Fiber",             "g"),
    ("1253",      "CHOL",       "Cholesterol",       "mg"),
    ("1093",      "SODIUM",     "Sodium",            "mg"),
    ("1092",      "POTASSIUM",  "Potassium",         "mg"),
    ("1087",      "CALCIUM",    "Calcium",           "mg"),
    ("1089",      "IRON",       "Iron",              "mg"),
    ("1090",      "MAGNESIUM",  "Magnesium",         "mg"),
    ("1091",      "PHOSPHORUS", "Phosphorus",        "mg"),
    ("1095",      "ZINC",       "Zinc",              "mg"),
    ("1103",      "SELENIUM",   "Selenium",          "ug"),
    ("1106",      "VIT_A",      "Vitamin A",         "ug"),
    ("1162",      "VIT_C",      "Vitamin C",         "mg"),
    ("1114",      "VIT_D",      "Vitamin D",         "ug"),
    ("1109",      "VIT_E",      "Vitamin E",         "mg"),
    ("1185",      "VIT_K",      "Vitamin K",         "ug"),
    ("1165",      "THIAMIN",    "Thiamin (B1)",      "mg"),
    ("1166",      "RIBOFLAVIN", "Riboflavin (B2)",   "mg"),
    ("1167",      "NIACIN",     "Niacin (B3)",       "mg"),
    ("1177",      "FOLATE",     "Folate",            "ug"),
    ("1178",      "VIT_B12",    "Vitamin B12",       "ug"),
]
N = len(NUTRIENTS)

# Volume units in ml, used to turn "1 cup = 240 g" style portions into a density.
ML = {"cup": 236.588, "fl oz": 29.5735, "tbsp": 14.7868, "tablespoon": 14.7868}

# ---------------------------------------------------------------------------
# Hand-picked SR Legacy foods: (regex matched from the start, display name).
# If a pattern matches several USDA entries, the shortest description is used.
# ---------------------------------------------------------------------------
SR_PICK = [
    # Vegetables
    (r"Potatoes, flesh and skin, raw$", "Potato (aloo), raw"),
    (r"Potatoes, boiled, cooked without skin, flesh, without salt$", "Potato (aloo), boiled"),
    (r"Sweet potato, raw, unprepared", "Sweet potato (shakarkandi), raw"),
    (r"Sweet potato, cooked, boiled, without skin", "Sweet potato (shakarkandi), boiled"),
    (r"Onions, raw$", "Onion (pyaz), raw"),
    (r"Onions, cooked, boiled, drained, without salt$", "Onion (pyaz), boiled"),
    (r"Tomatoes, red, ripe, raw, year round average", "Tomato (tamatar), raw"),
    (r"Spinach, raw$", "Spinach (palak), raw"),
    (r"Spinach, cooked, boiled, drained, without salt$", "Spinach (palak), boiled"),
    (r"Cauliflower, raw$", "Cauliflower (gobi), raw"),
    (r"Cauliflower, cooked, boiled, drained, without salt$", "Cauliflower (gobi), boiled"),
    (r"Cabbage, raw$", "Cabbage (patta gobi), raw"),
    (r"Cabbage, cooked, boiled, drained, without salt$", "Cabbage (patta gobi), boiled"),
    (r"Peas, green, raw$", "Green peas (matar), raw"),
    (r"Peas, green, cooked, boiled, drained, without salt$", "Green peas (matar), boiled"),
    (r"Eggplant, raw$", "Brinjal (baingan), raw"),
    (r"Eggplant, cooked, boiled, drained, without salt$", "Brinjal (baingan), boiled"),
    (r"Okra, raw$", "Okra (bhindi), raw"),
    (r"Okra, cooked, boiled, drained, without salt$", "Okra (bhindi), boiled"),
    (r"Carrots, raw$", "Carrot (gajar), raw"),
    (r"Carrots, cooked, boiled, drained, without salt$", "Carrot (gajar), boiled"),
    (r"Cucumber, with peel, raw$", "Cucumber (kheera), raw"),
    (r"Balsam-pear \(bitter gourd\), pods, raw$", "Bitter gourd (karela), raw"),
    (r"Balsam-pear \(bitter gourd\), pods, cooked, boiled, drained, without salt$", "Bitter gourd (karela), boiled"),
    (r"Gourd, white-flowered \(calabash\), raw$", "Bottle gourd (lauki), raw"),
    (r"Gourd, white-flowered \(calabash\), cooked, boiled, drained, without salt$", "Bottle gourd (lauki), boiled"),
    (r"Gourd, dishcloth \(towelgourd\), raw$", "Ridge gourd (turai), raw"),
    (r"Gourd, dishcloth \(towelgourd\), cooked, boiled, drained, without salt$", "Ridge gourd (turai), boiled"),
    (r"Drumstick pods, raw$", "Drumstick (sahjan), raw"),
    (r"Drumstick leaves, raw$", "Drumstick leaves (moringa), raw"),
    (r"Amaranth leaves, raw$", "Amaranth leaves (chaulai), raw"),
    (r"Amaranth leaves, cooked, boiled, drained, without salt$", "Amaranth leaves (chaulai), boiled"),
    (r"Coriander \(cilantro\) leaves, raw$", "Coriander leaves (dhania), raw"),
    (r"Spearmint, fresh$", "Mint (pudina), fresh"),
    (r"Ginger root, raw$", "Ginger (adrak), raw"),
    (r"Garlic, raw$", "Garlic (lehsun), raw"),
    (r"Peppers, hot chili, green, raw$", "Green chilli (hari mirch), raw"),
    (r"Peppers, hot chili, red, raw$", "Red chilli, raw"),
    (r"Peppers, sweet, green, raw$", "Capsicum, green, raw"),
    (r"Peppers, sweet, red, raw$", "Capsicum, red, raw"),
    (r"Radishes, raw$", "Radish (mooli), raw"),
    (r"Turnips, raw$", "Turnip (shalgam), raw"),
    (r"Beets, raw$", "Beetroot (chukandar), raw"),
    (r"Pumpkin, raw$", "Pumpkin (kaddu), raw"),
    (r"Squash, summer, all varieties, raw$", "Summer squash, raw"),
    (r"Mushrooms, white, raw$", "Mushroom, raw"),
    (r"Mustard greens, raw$", "Mustard greens (sarson), raw"),
    (r"Mustard greens, cooked, boiled, drained, without salt$", "Mustard greens (sarson), boiled"),
    (r"Beans, snap, green, raw$", "Green beans (french beans), raw"),
    (r"Beans, snap, green, cooked, boiled, drained, without salt$", "Green beans, boiled"),
    (r"Broccoli, raw$", "Broccoli, raw"),
    (r"Lettuce, cos or romaine, raw$", "Lettuce, raw"),
    (r"Kale, raw$", "Kale, raw"),
    (r"Corn, sweet, yellow, raw$", "Sweet corn (bhutta), raw"),
    (r"Taro, raw$", "Colocasia (arbi), raw"),
    (r"Cassava, raw$", "Tapioca root (kappa), raw"),
    (r"Lotus root, raw$", "Lotus root (kamal kakdi), raw"),
    (r"Jackfruit, raw$", "Jackfruit (kathal), raw"),
    (r"Plantains, green, raw$", "Raw banana (kaccha kela), raw"),
    (r"Onions, spring or scallions \(includes tops and bulb\), raw$", "Spring onion, raw"),
    (r"Tamarinds, raw$", "Tamarind (imli), raw"),
    (r"Bamboo shoots, raw$", "Bamboo shoots, raw"),
    # Fruits
    (r"Apples, raw, with skin", "Apple (seb), raw"),
    (r"Bananas, raw$", "Banana (kela), raw"),
    (r"Oranges, raw, all commercial varieties$", "Orange (santra), raw"),
    (r"Mangos, raw$", "Mango (aam), raw"),
    (r"Papayas, raw$", "Papaya (papita), raw"),
    (r"Guavas, common, raw$", "Guava (amrud), raw"),
    (r"Pomegranates, raw$", "Pomegranate (anar), raw"),
    (r"Grapes, red or green \(European type", "Grapes (angoor), raw"),
    (r"Watermelon, raw$", "Watermelon (tarbooz), raw"),
    (r"Melons, cantaloupe, raw$", "Muskmelon (kharbuja), raw"),
    (r"Pineapple, raw, all varieties$", "Pineapple (ananas), raw"),
    (r"Lemons, raw, without peel$", "Lemon (nimbu), raw"),
    (r"Limes, raw$", "Lime (nimbu), raw"),
    (r"Pears, raw$", "Pear (nashpati), raw"),
    (r"Peaches, yellow, raw$", "Peach (aadu), raw"),
    (r"Plums, raw$", "Plum (aloo bukhara), raw"),
    (r"Strawberries, raw$", "Strawberry, raw"),
    (r"Litchis, raw$", "Lychee (litchi), raw"),
    (r"Figs, raw$", "Fig (anjeer), raw"),
    (r"Dates, medjool$", "Dates (khajoor), medjool"),
    (r"Dates, deglet noor$", "Dates (khajoor), deglet noor"),
    (r"Sugar-apples", "Custard apple (sitaphal), raw"),
    (r"Kiwifruit, green, raw$", "Kiwi, raw"),
    (r"Cherries, sweet, raw$", "Cherry, raw"),
    (r"Apricots, raw$", "Apricot (khubani), raw"),
    (r"Nuts, coconut meat, raw$", "Coconut (nariyal), raw"),
    (r"Nuts, coconut water", "Coconut water (nariyal pani)"),
    (r"Raisins, dark, seedless", "Raisins (kishmish)"),
    # Pulses and legumes
    (r"Lentils, raw$", "Lentils (masoor, brown), raw"),
    (r"Lentils, pink or red, raw$", "Red lentils (masoor dal), raw"),
    (r"Lentils, mature seeds, cooked, boiled, without salt$", "Lentils (masoor), boiled"),
    (r"Pigeon peas \(red gram\), mature seeds, raw$", "Toor dal (pigeon pea), raw"),
    (r"Pigeon peas \(red gram\), mature seeds, cooked, boiled, without salt$", "Toor dal (pigeon pea), boiled"),
    (r"Mung beans, mature seeds, raw$", "Moong (mung bean), raw"),
    (r"Mung beans, mature seeds, cooked, boiled, without salt$", "Moong (mung bean), boiled"),
    (r"Mung beans, mature seeds, sprouted, raw$", "Moong sprouts, raw"),
    (r"Chickpeas \(garbanzo beans, bengal gram\), mature seeds, raw$", "Chana (chickpea), raw"),
    (r"Chickpeas \(garbanzo beans, bengal gram\), mature seeds, cooked, boiled, without salt$", "Chana (chickpea), boiled"),
    (r"Chickpea flour \(besan\)$", "Besan (chickpea flour)"),
    (r"Beans, kidney, all types, mature seeds, raw$", "Rajma (kidney beans), raw"),
    (r"Beans, kidney, all types, mature seeds, cooked, boiled, without salt$", "Rajma (kidney beans), boiled"),
    (r"Beans, black, mature seeds, raw$", "Black beans, raw"),
    (r"Beans, black, mature seeds, cooked, boiled, without salt$", "Black beans, boiled"),
    (r"Cowpeas, common \(blackeyes, crowder, southern\), mature seeds, raw$", "Lobia (black-eyed pea), raw"),
    (r"Cowpeas, common \(blackeyes, crowder, southern\), mature seeds, cooked, boiled, without salt$", "Lobia (black-eyed pea), boiled"),
    (r"Mothbeans, mature seeds, raw$", "Moth beans (matki), raw"),
    (r"Mothbeans, mature seeds, cooked, boiled, without salt$", "Moth beans (matki), boiled"),
    (r"Peas, split, mature seeds, cooked, boiled, without salt$", "Split peas (matar dal), boiled"),
    (r"Soybeans, mature seeds, raw$", "Soybean, raw"),
    (r"Tofu, raw, regular, prepared with calcium sulfate$", "Tofu, regular"),
    (r"Peanuts, all types, raw$", "Peanuts (moongphali), raw"),
    (r"Peanuts, all types, dry-roasted, without salt$", "Peanuts (moongphali), roasted"),
    # Grains and flours
    (r"Rice, white, long-grain, regular, raw, unenriched$", "White rice (basmati/long grain), raw"),
    (r"Rice, white, long-grain, regular, unenriched, cooked without salt$", "White rice (chawal), cooked"),
    (r"Rice, white, long-grain, parboiled, unenriched, cooked$", "Parboiled rice, cooked"),
    (r"Rice, white, long-grain, parboiled, unenriched, dry$", "Parboiled rice, raw"),
    (r"Rice, brown, long-grain, raw", "Brown rice, raw"),
    (r"Rice, brown, long-grain, cooked", "Brown rice, cooked"),
    (r"Rice flour, white, unenriched$", "Rice flour (chawal ka atta)"),
    (r"Wheat flour, whole-grain \(Includes", "Whole wheat flour (atta)"),
    (r"Wheat flour, white, all-purpose, enriched, bleached$", "Refined wheat flour (maida)"),
    (r"Semolina, enriched$", "Semolina (sooji/rava)"),
    (r"Tapioca, pearl, dry$", "Sabudana (tapioca pearls), dry"),
    (r"Millet, raw$", "Millet, raw"),
    (r"Millet, cooked$", "Millet, cooked"),
    (r"Millet flour$", "Millet flour"),
    (r"Sorghum grain$", "Jowar (sorghum), raw"),
    (r"Sorghum flour, whole-grain$", "Jowar flour (sorghum)"),
    (r"Buckwheat flour, whole-groat$", "Buckwheat flour (kuttu atta)"),
    (r"Amaranth grain, uncooked$", "Amaranth grain (rajgira), raw"),
    (r"Barley, pearled, raw$", "Barley (jau), raw"),
    (r"Cornmeal, degermed, enriched, yellow$", "Cornmeal (makki atta)"),
    (r"Cereals, oats, regular and quick, not fortified, dry$", "Oats, rolled, raw"),
    (r"Bulgur, dry$", "Bulgur (dalia), dry"),
    (r"Wheat bran, crude$", "Wheat bran (choker)"),
    (r"Pasta, dry, enriched$", "Pasta/vermicelli, dry"),
    (r"Pasta, cooked, enriched, without added salt$", "Pasta, cooked"),
    (r"Bread, white wheat$", "White bread, 1 slice type"),
    (r"Bread, whole-wheat, commercially prepared$", "Whole wheat bread"),
    # Dairy and eggs
    (r"Milk, whole, 3.25% milkfat, with added vitamin D$", "Milk, whole (cow)"),
    (r"Milk, indian buffalo, fluid$", "Milk, buffalo"),
    (r"Milk, reduced fat, fluid, 2% milkfat, with added vitamin A and vitamin D$", "Milk, 2% fat"),
    (r"Milk, nonfat, fluid, with added vitamin A and vitamin D", "Milk, skimmed"),
    (r"Milk, dry, whole, without added vitamin D$", "Milk powder, whole"),
    (r"Milk, dry, nonfat, regular, without added vitamin A and vitamin D$", "Milk powder, skimmed"),
    (r"Yogurt, plain, whole milk$", "Curd / yogurt (dahi), whole milk"),
    (r"Yogurt, plain, low fat$", "Curd / yogurt (dahi), low fat"),
    (r"Cream, fluid, heavy whipping$", "Cream (malai), heavy"),
    (r"Cream, fluid, half and half$", "Cream, half and half"),
    (r"Butter, salted$", "Butter (makhan), salted"),
    (r"Butter, Clarified butter \(ghee\)$", "Ghee (clarified butter)"),
    (r"Cheese, cottage, creamed, large or small curd$", "Cottage cheese"),
    (r"Cheese, cheddar \(", "Cheese, cheddar"),
    (r"Cheese, mozzarella, low moisture, part-skim$", "Cheese, mozzarella"),
    (r"Egg, whole, raw, fresh$", "Egg (anda), raw"),
    (r"Egg, whole, cooked, hard-boiled$", "Egg (anda), boiled"),
    (r"Egg, whole, cooked, fried$", "Egg (anda), fried"),
    (r"Egg, whole, cooked, scrambled$", "Egg (anda), scrambled"),
    (r"Egg, whole, cooked, poached$", "Egg (anda), poached"),
    (r"Egg, whole, cooked, omelet$", "Egg omelette, plain (USDA)"),
    (r"Egg, white, raw, fresh$", "Egg white, raw"),
    (r"Egg, yolk, raw, fresh$", "Egg yolk, raw"),
    (r"Egg, quail, whole, fresh, raw$", "Quail egg (bater), raw"),
    (r"Egg, duck, whole, fresh, raw$", "Duck egg, raw"),
    # Meat, fish
    (r"Chicken, broilers or fryers, meat only, raw$", "Chicken, meat only, raw"),
    (r"Chicken, broilers or fryers, meat only, cooked, roasted$", "Chicken, meat only, roasted"),
    (r"Chicken, broilers or fryers, breast, meat only, cooked, roasted$", "Chicken breast, roasted"),
    (r"Chicken, broilers or fryers, meat and skin, raw$", "Chicken with skin, raw"),
    (r"Game meat, goat, raw$", "Goat meat (mutton), raw"),
    (r"Game meat, goat, cooked, roasted$", "Goat meat (mutton), roasted"),
    (r"Lamb, ground, raw$", "Lamb mince, raw"),
    (r"Fish, carp, raw$", "Carp (rohu type), raw"),
    (r"Fish, carp, cooked, dry heat$", "Carp (rohu type), cooked"),
    (r"Fish, catfish, channel, farmed, raw$", "Catfish, raw"),
    (r"Fish, tilapia, raw$", "Tilapia, raw"),
    (r"Fish, mackerel, atlantic, raw$", "Mackerel (bangda), raw"),
    (r"Fish, sardine, atlantic, canned in oil, drained solids with bone$", "Sardine, canned"),
    (r"Fish, tuna, fresh, yellowfin, raw$", "Tuna, raw"),
    (r"Fish, salmon, atlantic, farmed, raw$", "Salmon, raw"),
    (r"Crustaceans, shrimp, raw$", "Prawns (jhinga), raw"),
    (r"Crustaceans, shrimp, cooked$", "Prawns (jhinga), cooked"),
    # Nuts and seeds
    (r"Nuts, almonds$", "Almonds (badam)"),
    (r"Nuts, cashew nuts, raw$", "Cashew (kaju), raw"),
    (r"Nuts, pistachio nuts, raw$", "Pistachio (pista), raw"),
    (r"Nuts, walnuts, english$", "Walnuts (akhrot)"),
    (r"Seeds, sesame seeds, whole, dried$", "Sesame seeds (til)"),
    (r"Seeds, flaxseed$", "Flax seeds (alsi)"),
    (r"Seeds, sunflower seed kernels, dried$", "Sunflower seeds"),
    (r"Seeds, pumpkin and squash seed kernels, dried$", "Pumpkin seeds"),
    (r"Seeds, chia seeds, dried$", "Chia seeds"),
    (r"Seeds, lotus seeds, dried$", "Makhana (lotus seeds), dried"),
    (r"Nuts, coconut meat, dried \(desiccated\), not sweetened$", "Coconut, dried (khopra)"),
    # Oils, sweeteners, spices, drinks
    (r"Oil, mustard$", "Mustard oil (sarson tel)"),
    (r"Oil, peanut, salad or cooking$", "Groundnut oil"),
    (r"Oil, sesame, salad or cooking$", "Sesame oil (til tel)"),
    (r"Oil, sunflower, linoleic, \(approx. 65%\)$", "Sunflower oil"),
    (r"Oil, coconut$", "Coconut oil"),
    (r"Oil, soybean, salad or cooking$", "Soybean oil"),
    (r"Oil, olive, salad or cooking$", "Olive oil"),
    (r"Oil, rice bran$", "Rice bran oil"),
    (r"Sugars, granulated$", "Sugar (cheeni)"),
    (r"Sugars, brown$", "Brown sugar"),
    (r"Honey$", "Honey (shahad)"),
    (r"Molasses$", "Molasses"),
    (r"Spices, curry powder$", "Curry powder"),
    (r"Spices, turmeric, ground$", "Turmeric (haldi), powder"),
    (r"Spices, cumin seed$", "Cumin (jeera)"),
    (r"Spices, coriander seed$", "Coriander seeds (dhania)"),
    (r"Spices, fenugreek seed$", "Fenugreek seeds (methi dana)"),
    (r"Spices, cardamom$", "Cardamom (elaichi)"),
    (r"Spices, cinnamon, ground$", "Cinnamon (dalchini), powder"),
    (r"Spices, cloves, ground$", "Cloves (laung), powder"),
    (r"Spices, pepper, black$", "Black pepper (kali mirch)"),
    (r"Spices, chili powder$", "Chilli powder (lal mirch)"),
    (r"Spices, pepper, red or cayenne$", "Cayenne pepper"),
    (r"Spices, fennel seed$", "Fennel seeds (saunf)"),
    (r"Spices, mustard seed, ground$", "Mustard seeds (sarson), ground"),
    (r"Spices, ginger, ground$", "Ginger (sonth), powder"),
    (r"Spices, garlic powder$", "Garlic powder"),
    (r"Spices, saffron$", "Saffron (kesar)"),
    (r"Salt, table$", "Salt (namak)"),
    (r"Beverages, tea, black, brewed, prepared with distilled water$", "Tea, black, brewed (no milk, no sugar)"),
    (r"Beverages, coffee, brewed, prepared with tap water$", "Coffee, black, brewed"),
]

# Indian dishes and staples taken straight from FNDDS (exact description, display name).
FNDDS_PICK = [
    ("Barfi or Burfi, Indian dessert", "Barfi (burfi)"),
    ("Beef curry", "Beef curry"),
    ("Biryani with chicken", "Chicken biryani"),
    ("Biryani with meat", "Mutton biryani"),
    ("Biryani with vegetables", "Vegetable biryani"),
    ("Bitter melon, cooked", "Bitter gourd (karela), cooked"),
    ("Bread, chappatti or roti", "Roti / chapati"),
    ("Bread, naan", "Naan"),
    ("Bread, paratha", "Paratha, plain"),
    ("Bread, puri", "Puri"),
    ("Channa Saag", "Chana saag (chickpea and spinach)"),
    ("Chicken curry", "Chicken curry"),
    ("Chicken curry with rice", "Chicken curry with rice"),
    ("Chutney", "Chutney"),
    ("Curry sauce", "Curry sauce"),
    ("Dal", "Dal (cooked lentil stew)"),
    ("Dosa, plain", "Dosa, plain"),
    ("Dosa, with filling", "Masala dosa (with filling)"),
    ("Firni, Indian pudding", "Firni (rice pudding)"),
    ("Fish curry", "Fish curry"),
    ("Fish curry with rice", "Fish curry with rice"),
    ("Fried okra", "Bhindi (okra), fried"),
    ("Idli", "Idli"),
    ("Lentil curry", "Lentil curry"),
    ("Lentil curry with rice", "Lentil curry with rice"),
    ("Lentils, from dried, no added fat", "Lentils, cooked, no added fat"),
    ("Mung beans, cooked", "Moong (mung beans), cooked"),
    ("Okra, fresh, cooked, no added fat", "Bhindi (okra), cooked, no oil"),
    ("Pakora", "Pakora"),
    ("Palak Paneer", "Palak paneer"),
    ("Pudding, rice", "Rice pudding"),
    ("Rice pilaf", "Rice pilaf"),
    ("Rice, white, with lentils, no added fat", "Rice with lentils (no added fat)"),
    ("Rice, white, cooked, no added fat", "White rice, cooked (no added fat)"),
    ("Rice, brown, cooked, no added fat", "Brown rice, cooked (no added fat)"),
    ("Rice, cooked with coconut milk", "Coconut rice"),
    ("Samosa", "Samosa"),
    ("Soup, lentil", "Lentil soup"),
    ("Upma", "Upma"),
    ("Vegetable curry", "Vegetable curry"),
    ("Vegetable curry with rice", "Vegetable curry with rice"),
    ("Buttermilk", "Buttermilk (chaas)"),
    ("Coconut milk", "Coconut milk"),
]

# Ingredient keys used in tools/indian_recipes.json -> (source, regex, optional fixed density)
# Fast food from the USDA SR Legacy data (restaurant chain items) and FNDDS (generic)
FAST_SR = [
    (r"McDONALD'S, BIG MAC$", "Big Mac (McDonald's)"),
    (r"McDONALD'S, Hamburger$", "Hamburger (McDonald's)"),
    (r"McDONALD'S, Cheeseburger$", "Cheeseburger (McDonald's)"),
    (r"McDONALD'S, QUARTER POUNDER with Cheese$", "Quarter Pounder with cheese (McDonald's)"),
    (r"McDONALD'S, McCHICKEN Sandwich$", "McChicken (McDonald's)"),
    (r"McDONALD'S, FILET-O-FISH$", "Filet-O-Fish (McDonald's)"),
    (r"McDONALD'S, Chicken McNUGGETS$", "Chicken McNuggets (McDonald's)"),
    (r"McDONALD'S, french fries$", "French fries (McDonald's)"),
    (r"McDONALD'S, Hash Brown$", "Hash brown (McDonald's)"),
    (r"McDONALD'S, Egg McMUFFIN$", "Egg McMuffin (McDonald's)"),
    (r"McDONALD'S, McFLURRY with OREO cookies$", "McFlurry with Oreo (McDonald's)"),
    (r"McDONALD'S, Hot Fudge Sundae$", "Hot fudge sundae (McDonald's)"),
    (r"BURGER KING, WHOPPER, with cheese$", "Whopper with cheese (Burger King)"),
    (r"BURGER KING, Hamburger$", "Hamburger (Burger King)"),
    (r"BURGER KING, french fries$", "French fries (Burger King)"),
    (r"BURGER KING, Onion Rings$", "Onion rings (Burger King)"),
    (r"BURGER KING, Vanilla Shake$", "Vanilla shake (Burger King)"),
    (r"KFC, Popcorn Chicken$", "Popcorn chicken (KFC)"),
    (r"KFC, Crispy Chicken Strips$", "Crispy chicken strips (KFC)"),
    (r"KFC, Coleslaw$", "Coleslaw (KFC)"),
    (r"KFC, biscuit$", "Biscuit (KFC)"),
    (r"WENDY'S, Chicken Nuggets$", "Chicken nuggets (Wendy's)"),
    (r"WENDY'S, french fries$", "French fries (Wendy's)"),
    (r"WENDY'S, CLASSIC SINGLE Hamburger, with cheese$", "Classic single with cheese (Wendy's)"),
    (r"TACO BELL, Bean Burrito$", "Bean burrito (Taco Bell)"),
    (r"TACO BELL, Nachos Supreme$", "Nachos supreme (Taco Bell)"),
    (r"TACO BELL, Soft Taco with steak$", "Soft taco with steak (Taco Bell)"),
    (r"TACO BELL, BURRITO SUPREME with chicken$", "Burrito supreme with chicken (Taco Bell)"),
    (r'PIZZA HUT 14" Cheese Pizza, Hand-Tossed Crust$', "Cheese pizza, hand-tossed (Pizza Hut)"),
    (r'PIZZA HUT 14" Pepperoni Pizza, Pan Crust$', "Pepperoni pizza, pan crust (Pizza Hut)"),
    (r"PIZZA HUT, breadstick, parmesan garlic$", "Garlic breadstick (Pizza Hut)"),
    (r"DOMINO'S 14\" Cheese Pizza, Crunchy Thin Crust$", "Cheese pizza, thin crust (Domino's)"),
    (r"ARBY'S, roast beef sandwich, classic$", "Roast beef sandwich (Arby's)"),
    (r"Fast foods, nachos, with cheese$", "Nachos with cheese"),
    (r"Fast foods, onion rings, breaded and fried$", "Onion rings"),
    (r"Fast foods, fish sandwich, with tartar sauce$", "Fish sandwich"),
    (r"Fast foods, quesadilla, with chicken$", "Chicken quesadilla"),
    (r"Fast foods, chicken tenders$", "Chicken tenders"),
    (r"Fast foods, shrimp, breaded and fried$", "Fried breaded shrimp"),
    (r"Fast foods, burrito, with beans and cheese$", "Bean and cheese burrito"),
]
FAST_FNDDS = [
    (r"Hot dog, NFS$", "Hot dog"),
    (r"Soft drink, cola$", "Cola (soft drink)"),
        (r"Pizza, cheese, stuffed crust$", "Cheese pizza, stuffed crust"),
    
    (r"Chicken nuggets, from fast food$", "Chicken nuggets"),
    (r"Milk shake, fast food, flavors other than chocolate$", "Milkshake (vanilla)"),
    (r"Milk shake, fast food, chocolate$", "Milkshake (chocolate)"),
    (r"Grilled cheese sandwich, NFS$", "Grilled cheese sandwich"),
    (r"Egg roll, with beef and/or pork$", "Egg roll"),
    (r"Taco, meat, no cheese$", "Taco"),
]

# One serving of a food: display name -> (grams, word). Shown as an extra measuring unit.
SERVING = {
    "Egg (anda), raw": (50, "egg"), "Egg (anda), boiled": (50, "egg"), "Egg (anda), fried": (46, "egg"),
    "Egg (anda), scrambled": (61, "egg"), "Egg (anda), poached": (50, "egg"),
    "Egg omelette, plain (USDA)": (61, "egg"), "Egg white, raw": (33, "white"), "Egg yolk, raw": (17, "yolk"),
    "Quail egg (bater), raw": (9, "egg"), "Duck egg, raw": (70, "egg"),
    "Roti / chapati": (40, "roti"), "Naan": (90, "naan"), "Paratha, plain": (80, "paratha"),
    "Puri": (25, "puri"), "Idli": (40, "idli"), "Dosa, plain": (100, "dosa"), "Samosa": (60, "samosa"),
    "Banana (kela), raw": (118, "banana"), "Apple (seb), raw": (182, "apple"),
    "White bread, 1 slice type": (28, "slice"), "Whole wheat bread": (28, "slice"),
}
# Recipes whose whole batch is one serving: name prefix -> word
SERVING_WHOLE = [
    ("Plain dosa", "dosa"), ("Masala dosa", "dosa"), ("Uttapam", "uttapam"), ("Appam", "appam"),
    ("Kerala parotta", "parotta"), ("Luchi", "luchi"), ("Baati", "baati"), ("Bajra roti", "roti"),
    ("Makki di roti", "roti"), ("Pyaaz kachori", "kachori"), ("Bhatura", "bhatura"), ("Pav (bread", "pav"),
    ("Vada pav", "vada pav"), ("Veg burger", "burger"), ("Veg grilled sandwich", "sandwich"),
    ("Paneer kathi roll", "roll"), ("Chicken kathi roll", "roll"), ("Egg roll (street", "roll"),
    ("Paneer paratha", "paratha"), ("Aloo paratha", "paratha"), ("Veg momos", "6 pcs"),
    ("Chicken momos", "6 pcs"), ("Pani puri", "6 pcs"), ("Koki", "koki"), ("Puran poli", "poli"),
    ("Thalipeeth", "thalipeeth"), ("Litti chokha", "litti"), ("Mitho lolo", "lolo"),
    ("Chicken shawarma wrap", "wrap"), ("Chicken shawarma plate", "plate"), ("Crispy chicken burger", "burger"),
    ("Chicken sandwich", "sandwich"), ("Masala omelette", "omelette"), ("Plain omelette", "omelette"),
    ("Egg white omelette", "omelette"), ("Bread omelette", "omelette"), ("Egg paratha", "paratha"),
    ("Egg dosa", "dosa"), ("Egg sandwich", "sandwich"), ("French toast", "serving"),
    ("Dal pakwan", "serving"), ("Chicken seekh kebab", "2 pcs"), ("Chicken lollipop", "4 pcs"),
]

# Region filter chips in the app. Index 0 means "no region".
REGIONS = ["", "Everyday", "North Indian", "Gujarati", "Rajasthani", "Maharashtrian", "Sindhi",
           "South Indian", "Bengali", "Goan", "Fast food", "Chicken", "Eggs", "Protein"]

INGREDIENTS = {
    "water": ("zero", None),
    "bajra_flour": ("sr", r"Millet flour$"),
    "jowar_flour": ("sr", r"Sorghum flour, whole-grain$"),
    "rice_flour": ("sr", r"Rice flour, white, unenriched$"),
    "cornmeal": ("sr", r"Cornmeal, whole-grain, yellow$"),
    "jaggery": ("sr", r"Sugars, brown$"),
    "sesame": ("sr", r"Seeds, sesame seeds, whole, dried$"),
    "spinach": ("sr", r"Spinach, raw$"),
    "mustard_greens": ("sr", r"Mustard greens, raw$"),
    "pumpkin": ("sr", r"Pumpkin, raw$"),
    "drumstick": ("sr", r"Drumstick pods, raw$"),
    "almond": ("sr", r"Nuts, almonds$"),
    "pistachio": ("sr", r"Nuts, pistachio nuts, raw$"),
    "banana": ("sr", r"Bananas, raw$"),
    "fish": ("sr", r"Fish, tilapia, raw$"),
    "green_beans": ("sr", r"Beans, snap, green, raw$"),
    "sweet_potato": ("sr", r"Sweet potato, raw, unprepared"),
    "fennel": ("sr", r"Spices, fennel seed$"),
    "coriander_seed": ("sr", r"Spices, coriander seed$"),
    "fenugreek": ("sr", r"Spices, fenugreek seed$"),
    "pork": ("sr", r"Pork, fresh, loin, whole, separable lean and fat, raw$"),
    "coconut_oil": ("sr", r"Oil, coconut$"),
    "mustard_oil": ("sr", r"Oil, mustard$"),
    "chana_raw": ("sr", r"Chickpeas \(garbanzo beans, bengal gram\), mature seeds, raw$"),
    "moong_raw": ("sr", r"Mung beans, mature seeds, raw$"),
    "pasta_dry": ("sr", r"Pasta, dry, enriched$"),
    "bread": ("sr", r"Bread, white, commercially prepared \(includes soft bread crumbs\)$"),
    "egg_raw": ("sr", r"Egg, whole, raw, fresh$"),
    "egg_white": ("sr", r"Egg, white, raw, fresh$"),
    "mayo": ("sr", r"Salad dressing, mayonnaise, regular$"),
    "capsicum": ("sr", r"Peppers, sweet, green, raw$"),
    "rice_cooked": ("sr", r"Rice, white, long-grain, regular, unenriched, cooked without salt$"),
    "rice_raw": ("sr", r"Rice, white, long-grain, regular, raw, unenriched$"),
    "toor_boiled": ("sr", r"Pigeon peas \(red gram\), mature seeds, cooked, boiled, without salt$"),
    "moong_boiled": ("sr", r"Mung beans, mature seeds, cooked, boiled, without salt$"),
    "lentil_boiled": ("sr", r"Lentils, mature seeds, cooked, boiled, without salt$"),
    "chana_boiled": ("sr", r"Chickpeas \(garbanzo beans, bengal gram\), mature seeds, cooked, boiled, without salt$"),
    "rajma_boiled": ("sr", r"Beans, kidney, all types, mature seeds, cooked, boiled, without salt$"),
    "blackbean_boiled": ("sr", r"Beans, black, mature seeds, cooked, boiled, without salt$"),
    "lobia_boiled": ("sr", r"Cowpeas, common \(blackeyes, crowder, southern\), mature seeds, cooked, boiled, without salt$"),
    "besan": ("sr", r"Chickpea flour \(besan\)$"),
    "atta": ("sr", r"Wheat flour, whole-grain \(Includes"),
    "maida": ("sr", r"Wheat flour, white, all-purpose, enriched, bleached$"),
    "semolina": ("sr", r"Semolina, enriched$"),
    "tapioca_pearl": ("sr", r"Tapioca, pearl, dry$"),
    "potato_boiled": ("sr", r"Potatoes, boiled, cooked without skin, flesh, without salt$"),
    "potato_raw": ("sr", r"Potatoes, flesh and skin, raw$"),
    "onion": ("sr", r"Onions, raw$"),
    "tomato": ("sr", r"Tomatoes, red, ripe, raw, year round average"),
    "cauliflower": ("sr", r"Cauliflower, raw$"),
    "cabbage": ("sr", r"Cabbage, raw$"),
    "peas": ("sr", r"Peas, green, raw$"),
    "eggplant": ("sr", r"Eggplant, raw$"),
    "okra": ("sr", r"Okra, raw$"),
    "carrot": ("sr", r"Carrots, raw$"),
    "cucumber": ("sr", r"Cucumber, with peel, raw$"),
    "bottle_gourd": ("sr", r"Gourd, white-flowered \(calabash\), raw$"),
    "bitter_gourd": ("sr", r"Balsam-pear \(bitter gourd\), pods, raw$"),
    "ginger": ("sr", r"Ginger root, raw$"),
    "garlic": ("sr", r"Garlic, raw$"),
    "green_chili": ("sr", r"Peppers, hot chili, green, raw$"),
    "coriander_leaves": ("sr", r"Coriander \(cilantro\) leaves, raw$"),
    "tamarind": ("sr", r"Tamarinds, raw$"),
    "mango": ("sr", r"Mangos, raw$"),
    "coconut": ("sr", r"Nuts, coconut meat, raw$"),
    "coconut_milk": ("sr", r"Nuts, coconut milk, canned \(liquid expressed from grated meat and water\)$"),
    "milk": ("sr", r"Milk, whole, 3.25% milkfat, with added vitamin D$"),
    "milk_powder": ("sr", r"Milk, dry, whole, without added vitamin D$"),
    "yogurt": ("sr", r"Yogurt, plain, whole milk$"),
    "cream": ("sr", r"Cream, fluid, heavy whipping$"),
    "butter": ("sr", r"Butter, salted$"),
    "ghee": ("sr", r"Butter, Clarified butter \(ghee\)$"),
    "paneer": ("sr", r"Cheese, mozzarella, whole milk$"),
    "oil": ("sr", r"Oil, sunflower, linoleic, \(approx. 65%\)$"),
    "sugar": ("sr", r"Sugars, granulated$"),
    "salt": ("sr", r"Salt, table$"),
    "tea": ("sr", r"Beverages, tea, black, brewed, prepared with distilled water$"),
    "peanuts": ("sr", r"Peanuts, all types, dry-roasted, without salt$"),
    "cashew": ("sr", r"Nuts, cashew nuts, raw$"),
    "raisins": ("sr", r"Raisins, dark, seedless"),
    "lemon_juice": ("sr", r"Lemon juice, raw$"),
    "chicken_raw": ("sr", r"Chicken, broilers or fryers, meat only, raw$"),
    "chicken_breast_raw": ("foundation", r"Chicken, breast, boneless, skinless, raw$"),
    "goat_raw": ("sr", r"Game meat, goat, raw$"),
    "egg_boiled": ("sr", r"Egg, whole, cooked, hard-boiled$"),
    "egg_scrambled": ("sr", r"Egg, whole, cooked, scrambled$"),
    "shrimp_raw": ("sr", r"Crustaceans, shrimp, raw$"),
    "cumin": ("sr", r"Spices, cumin seed$"),
    "turmeric": ("sr", r"Spices, turmeric, ground$"),
    "chili_powder": ("sr", r"Spices, chili powder$"),
    "garam_masala": ("sr", r"Spices, curry powder$"),
    "curry_powder": ("sr", r"Spices, curry powder$"),
    "pepper": ("sr", r"Spices, pepper, black$"),
    "mustard_seed": ("sr", r"Spices, mustard seed, ground$"),
    "cardamom": ("sr", r"Spices, cardamom$"),
}


def read_csv(path):
    with open(path, newline="", encoding="utf-8") as f:
        return list(csv.DictReader(f))


def parse_fraction(s):
    s = s.strip()
    if "/" in s:
        a, b = s.split("/", 1)
        return float(a) / float(b)
    return float(s)


def load_source(folder, data_type, by_nbr=False):
    """Returns dict fdc_id -> {desc, vec, dens}.
    The FNDDS file stores nutrient numbers (nutrient_nbr) in the nutrient_id column,
    so for FNDDS (by_nbr=True) they are translated to nutrient ids first."""
    foods = {r["fdc_id"]: {"desc": r["description"].strip(), "vec": [-1.0] * N, "dens": []}
             for r in read_csv(folder + "/food.csv") if r["data_type"] == data_type}

    wanted = {}
    for slot, (ids, _, _, _) in enumerate(NUTRIENTS):
        for rank, nid in enumerate(ids.split("|")):
            wanted[nid] = (slot, rank)
    id_by_nbr = {}
    if by_nbr:
        for r in read_csv(folder + "/nutrient.csv"):
            id_by_nbr.setdefault(r["nutrient_nbr"], r["id"])
    best = {}
    for r in read_csv(folder + "/food_nutrient.csv"):
        fid, nid = r["fdc_id"], r["nutrient_id"]
        if by_nbr:
            nid = id_by_nbr.get(nid, "")
        if fid not in foods or nid not in wanted or r["amount"] == "":
            continue
        slot, rank = wanted[nid]
        if (fid, slot) not in best or rank < best[(fid, slot)]:
            best[(fid, slot)] = rank
            foods[fid]["vec"][slot] = float(r["amount"])

    # Density from volume portions (cup, fl oz, tablespoon)
    try:
        units = {r["id"]: r["name"] for r in read_csv(folder + "/measure_unit.csv")}
        for r in read_csv(folder + "/food_portion.csv"):
            fid = r["fdc_id"]
            if fid not in foods or not r["gram_weight"]:
                continue
            grams = float(r["gram_weight"])
            if grams <= 0:
                continue
            ml = None
            unit = units.get(r["measure_unit_id"], "")
            if unit in ML and r["amount"]:
                ml = float(r["amount"]) * ML[unit]
            else:
                # SR Legacy: amount + modifier such as "cup", "cup slices", "tbsp", "fl oz"
                mod = (r["modifier"] or "").strip().lower()
                m = re.match(r"(cup|fl oz|tbsp)\b", mod)
                if m and r["amount"] and "whipped" not in mod:
                    ml = float(r["amount"]) * ML[m.group(1)]
                else:
                    # FNDDS: portion_description such as "1 cup", "1/2 cup", "1 fl oz", "1 tablespoon"
                    text = (r["portion_description"] or "").strip().lower()
                    m = re.fullmatch(r"(\d+(?:\.\d+)?|\d+/\d+)?\s*(cup|fl oz|tablespoon|tbsp)", text)
                    if m:
                        qty = parse_fraction(m.group(1)) if m.group(1) else 1.0
                        ml = qty * ML[m.group(2)]
            if ml and ml > 0:
                foods[fid]["dens"].append(grams / ml)
    except FileNotFoundError:
        pass
    return foods


def density_of(item):
    if not item["dens"]:
        return -1.0
    d = statistics.median(item["dens"])
    return d if 0.03 <= d <= 2.5 else -1.0


def pick(foods, regex, label, warn):
    """Find the USDA entry whose description matches regex from the start."""
    rx = re.compile(regex, re.I)
    hits = [v for v in foods.values() if rx.match(v["desc"])]
    if not hits:
        warn.append("NOT FOUND: %s (%s)" % (label, regex))
        return None
    hits.sort(key=lambda v: len(v["desc"]))
    if len(hits) > 1:
        warn.append("ambiguous (%d matches, using '%s'): %s" % (len(hits), hits[0]["desc"][:60], label))
    return hits[0]


def title_case_name(s):
    return s.title().replace("'S", "'s")


def cpp_string(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--foundation", required=True)
    ap.add_argument("--sr", required=True)
    ap.add_argument("--fndds", required=True)
    ap.add_argument("--recipes", required=True)
    ap.add_argument("--out", required=True)
    a = ap.parse_args()

    warn = []
    foundation = load_source(a.foundation, "foundation_food")
    sr = load_source(a.sr, "sr_legacy_food")
    fndds = load_source(a.fndds, "survey_fndds_food", by_nbr=True)

    entries = {}   # lowercase display name -> dict(name, vec, dens, est)

    def add(name, vec, dens, est, priority, region=""):
        key = name.lower()
        if key in entries and entries[key]["priority"] <= priority:
            return
        entries[key] = {"name": name, "vec": vec, "dens": dens, "est": est, "priority": priority,
                        "region": REGIONS.index(region)}

    # 1. Recipes (estimates) - highest priority
    data = json.load(open(a.recipes, encoding="utf-8"))
    for rec in data["recipes"]:
        total_mass = 0.0
        sums = [0.0] * N
        missing_mass = [0.0] * N
        for key, grams in rec["ingredients"]:
            kind, rx = INGREDIENTS[key]
            total_mass += grams
            if kind == "zero":
                continue
            src = {"sr": sr, "fndds": fndds, "foundation": foundation}[kind]
            item = pick(src, rx, "ingredient %s in %s" % (key, rec["name"]), warn)
            if item is None:
                continue
            for n in range(N):
                v = item["vec"][n]
                if v < 0:
                    missing_mass[n] += grams
                else:
                    sums[n] += v * grams / 100.0
        mass = total_mass - rec.get("loss", 0)
        if mass <= 0:
            warn.append("bad mass for " + rec["name"])
            continue
        vec = []
        for n in range(N):
            # Ingredients with no value count as zero only if they are a tiny part of the dish
            if missing_mass[n] > 0.05 * total_mass:
                vec.append(-1.0)
            else:
                vec.append(round(sums[n] / mass * 100.0, 3))
        add(rec["name"], vec, float(rec.get("density", -1)), True, 0, rec.get("region", ""))
        entries[rec["name"].lower()]["serving"] = None
        for prefix, word in SERVING_WHOLE:
            if rec["name"].startswith(prefix):
                entries[rec["name"].lower()]["serving"] = (round(mass, 1), word)
                break

    # 1b. Packaged products, from the numbers printed on the label (per serving)
    keys = [k for _, k, _, _ in NUTRIENTS]
    for prod in data.get("products", []):
        g = float(prod["serving_g"])
        vec = [-1.0] * N
        for k, v in prod["per_serving"].items():
            vec[keys.index(k)] = round(v / g * 100.0, 3)
        add(prod["name"], vec, float(prod.get("density", -1)), True, 0, prod.get("region", "Protein"))
        entries[prod["name"].lower()]["serving"] = (g, prod["serving_word"])

    # 2. FNDDS dishes
    for desc, display in FNDDS_PICK:
        item = pick(fndds, "^" + re.escape(desc) + "$", "FNDDS " + desc, warn)
        if item:
            add(display, item["vec"], density_of(item), False, 1)

    # 3. SR Legacy picks
    for rx, display in SR_PICK:
        item = pick(sr, rx, "SR " + display, warn)
        if item:
            add(display, item["vec"], density_of(item), False, 2)

    # 3b. Fast food
    for rx, display in FAST_SR:
        item = pick(sr, rx, "SR fast " + display, warn)
        if item:
            add(display, item["vec"], density_of(item), False, 2, "Fast food")
    for rx, display in FAST_FNDDS:
        item = pick(fndds, rx, "FNDDS fast " + display, warn)
        if item:
            add(display, item["vec"], density_of(item), False, 1, "Fast food")

    # 4. Foundation Foods (US generic foods)
    for item in foundation.values():
        if item["vec"][0] >= 0:
            add(title_case_name(item["desc"]), item["vec"], density_of(item), False, 3)

    # Serving sizes for generic foods, and region tags for chicken and egg foods
    by_display = {k: v for k, v in entries.items()}
    for name, (g, word) in SERVING.items():
        if name.lower() in by_display:
            by_display[name.lower()]["serving"] = (g, word)
    for e in entries.values():
        if e["region"] == 0:
            if re.search(r"chicken|shawarma", e["name"], re.I):
                e["region"] = REGIONS.index("Chicken")
            elif re.search(r"\begg\b|\beggs\b|\(anda\)|omelet", e["name"], re.I):
                e["region"] = REGIONS.index("Eggs")

    rows = sorted(entries.values(), key=lambda e: e["name"].lower())
    rows = [r for r in rows if r["vec"][0] >= 0]

    with open(a.out, "w", encoding="utf-8") as out:
        out.write("// Generated by tools/build_food_data.py. Do not edit by hand.\n")
        out.write("// Sources: USDA FoodData Central (Foundation Foods, SR Legacy, FNDDS), CC0 1.0.\n")
        out.write("// Entries with estimate = true are home-style recipes calculated from USDA ingredients.\n")
        out.write("#pragma once\n\n#include <cstddef>\n\n")
        out.write("struct NutrientInfo { const char* key; const char* label; const char* unit; };\n\n")
        out.write("constexpr std::size_t kNutrientCount = %d;\n" % N)
        out.write("constexpr NutrientInfo kNutrients[kNutrientCount] = {\n")
        for _, key, label, unit in NUTRIENTS:
            out.write('    {"%s", "%s", "%s"},\n' % (key, label, unit))
        out.write("};\n\n")
        out.write("// per100g: amounts per 100 g (-1 = no data). gramsPerMl: density for bowl measures (-1 = unknown). servingG/servingName: one piece or scoop (-1 = none).\n")
        out.write("struct FoodRecord { const char* name; float gramsPerMl; bool estimate; unsigned char region; float servingG; const char* servingName; float per100g[kNutrientCount]; };\n\n")
        out.write("// Region 0 = none. Indices match kRegions.\n")
        out.write("constexpr int kRegionCount = %d;\n" % len(REGIONS))
        out.write("constexpr const char* kRegions[kRegionCount] = {%s};\n\n" % ", ".join(cpp_string(x) for x in REGIONS))
        out.write("constexpr std::size_t kFoodCount = %d;\n" % len(rows))
        out.write("constexpr FoodRecord kFoods[kFoodCount] = {\n")
        for r in rows:
            nums = ", ".join("%g" % v for v in r["vec"])
            serving = r.get("serving")
            out.write("    {%s, %g, %s, %d, %g, %s, {%s}},\n" % (
                cpp_string(r["name"]), round(r["dens"], 3) if r["dens"] > 0 else -1,
                "true" if r["est"] else "false", r["region"],
                serving[0] if serving else -1, cpp_string(serving[1]) if serving else '""', nums))
        out.write("};\n")

    # Report
    by_src = {0: 0, 1: 0, 2: 0, 3: 0}
    for r in rows:
        by_src[r["priority"]] += 1
    print("Wrote %d foods to %s" % (len(rows), a.out))
    print("  recipes: %d   FNDDS: %d   SR Legacy: %d   Foundation: %d" % (by_src[0], by_src[1], by_src[2], by_src[3]))
    print("  with a bowl density: %d" % sum(1 for r in rows if r["dens"] > 0))
    if warn:
        print("\nWARNINGS (%d):" % len(warn))
        for w in warn:
            print("  " + w)
    print("\nRecipe check (kcal, protein, fat, carbs per 100 g):")
    for r in rows:
        if r["priority"] == 0:
            v = r["vec"]
            print("  %-38s %6.0f %5.1f %5.1f %5.1f   density %s" % (r["name"][:38], v[0], v[1], v[2], v[4], r["dens"] if r["dens"] > 0 else "-"))


if __name__ == "__main__":
    main()
