#pragma once

#include <stdint.h>
#include "font.h"

// Text sizes and positions (TIN-1509), in one place.
//
// Sizes: each text names a Figtree atlas, kFigtree<Weight><px>[Digits] (Weight SemiBold or
// Medium, px the em size; Digits = only 0-9 and %). To try another size, change the name here
// and regenerate font_figtree.h; the generator builds exactly the atlases this file names:
//
//   python scripts/gen-font.py <folder with Figtree-SemiBold.ttf, Figtree-Medium.ttf>
//
// Positions: the y of a text is the centre of its capital letters (font.h fontBaseline).

// Ready face, classic (disc and ring).
inline constexpr const DispFont &kFontNameClassic = kFigtreeSemiBold24;
inline constexpr const DispFont &kFontSceneClassic = kFigtreeMedium12;
static const int16_t kNameY = 92;
static const int16_t kSceneY = 118;  // 26 px below the name, centre to centre

// Ready face, Fill.
inline constexpr const DispFont &kFontNameFill = kFigtreeSemiBold30;
inline constexpr const DispFont &kFontSceneFill = kFigtreeMedium14;
inline constexpr const DispFont &kFontLevelFill = kFigtreeSemiBold40Digits;  // "57%" while dragging
inline constexpr const DispFont &kFontOffFill = kFigtreeSemiBold30;  // "Off" in its place (the off zone)
static const int16_t kFillNameY = 104;
static const int16_t kFillSceneY = 147;  // 43 px below the name, centre to centre
static const int16_t kFillNumY = 154;

// Status screens (boot, Wi-Fi, Bridge, errors, update): small lines and the large one.
inline constexpr const DispFont &kFontStatus = kFigtreeMedium14;
inline constexpr const DispFont &kFontStatusLarge = kFigtreeSemiBold24;
