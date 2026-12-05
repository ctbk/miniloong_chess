#include "graphics.hpp"
#include "svg_pixels.hpp"
#include "layout.hpp"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

namespace fs = std::filesystem;
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    const fs::path folder = fs::path(argv[1]) / "raster-test";
    try {
        fs::create_directories(folder);
        check(SDL_Init(SDL_INIT_VIDEO) == 0, "SDL init");
        auto* surface = SDL_CreateRGBSurfaceWithFormat(0, 128, 128, 32, SDL_PIXELFORMAT_RGBA32);
        check(surface, "Surface");
        auto* renderer = SDL_CreateSoftwareRenderer(surface);
        check(renderer, "Renderer");
        {
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            drawPerformanceFill(renderer, {64, 64}, 50, {{64, 14}, {114, 64}, {64, 114}, {14, 64}});
            std::vector<unsigned char> pixels(128 * 128 * 4);
            check(SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_RGBA32, pixels.data(), 128*4) == 0,
                  "Read performance gradient");
            auto channel = [&](int x, int y, int c) { return pixels[(y*128+x)*4+c]; };
            check(channel(64, 24, 1) > channel(64, 64, 1), "Performance fill grows more opaque toward axis maximum");
            check(channel(64, 64, 2) > channel(64, 64, 1) && channel(64, 24, 1) > channel(64, 24, 0),
                  "Performance fill uses rating graph blue/turquoise tint");
            check(channel(20, 20, 1) == 0 && channel(110, 20, 1) == 0, "Fill stays inside performance polygon");
            SDL_BlendMode blend;
            SDL_GetRenderDrawBlendMode(renderer, &blend);
            check(blend == SDL_BLENDMODE_NONE, "Performance fill preserves blend mode");
            StaticLayer layer;
            int paints = 0;
            const SDL_Rect bounds{14, 14, 101, 101};
            const auto paint = [&](SDL_Renderer* target) {
                ++paints;
                drawPerformanceFill(target, {64, 64}, 50, {{64, 14}, {114, 64}, {64, 114}, {14, 64}});
                drawGraphStroke(target, bounds, {{{20, 28}, {50, 58}}, {{30, 110}, {20, 90}}},
                                {65, 79, 94, 255}, 0.5f);
                drawGraphStroke(target, bounds, {{{78, 24}, {104, 50}}}, ratingGraphColor, 0.9f);
            };
            for (int redraw = 0; redraw < 20; ++redraw)
                check(layer.draw(renderer, bounds, paint), "Performance graph cache draws");
            check(paints == 1, "Repeated performance redraws rasterize and upload only once");
            check(SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_RGBA32, pixels.data(), 128*4) == 0,
                  "Read cached performance strokes");
            check(channel(28, 36, 1) == 79 && channel(29, 36, 1) > 30 && channel(29, 36, 1) < 79,
                  "Thin diagonal grid stroke has fractional edge coverage");
            check(channel(25, 100, 1) == 79 && channel(26, 100, 1) > 30 && channel(26, 100, 1) < 79,
                  "Steep reversed grid stroke keeps its antialiased edge");
            check(channel(86, 32, 1) == ratingGraphColor.g && channel(87, 32, 1) > 30 &&
                      channel(87, 32, 1) < ratingGraphColor.g,
                  "Diagonal profile stroke has fractional edge coverage");
            layer.reset();
            check(layer.draw(renderer, bounds, paint) && paints == 2, "Invalidating performance cache rebuilds once");
            int compactPaints = 0;
            const SDL_Rect compactBounds{9, 9, 67, 67};
            const auto compactPaint = [&](SDL_Renderer* target) {
                ++compactPaints;
                int width = 0, height = 0;
                SDL_GetRendererOutputSize(target, &width, &height);
                check(width == 76 && height == 76, "Cache canvas is allocated at the scaled pixel size");
                drawGraphStroke(target, compactBounds, {{{16, 20}, {36, 40}}}, ratingGraphColor, 0.6f);
            };
            SDL_RenderSetScale(renderer, 2.0f / 3.0f, 2.0f / 3.0f);
            check(layer.draw(renderer, bounds, compactBounds, compactPaint) && compactPaints == 1,
                  "Resizing repaints the cached layer at drawable size");
            check(layer.draw(renderer, bounds, compactBounds, compactPaint) && compactPaints == 1,
                  "Compact graph redraw reuses the cached pixels");
            SDL_RenderSetScale(renderer, 1, 1);
            check(layer.draw(renderer, bounds, paint) && paints == 3, "Returning to full size repaints once");
        }
        for (const float scale : {1.0f, 2.0f / 3.0f}) {
            SDL_RenderSetScale(renderer, scale, scale);
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            drawScaledOutline(renderer, {11, 14, 27, 27}, normalTextColor);
            std::vector<unsigned char> pixels(128 * 128 * 4);
            check(SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_RGBA32, pixels.data(), 128 * 4) == 0,
                  "Read calendar outline");
            const auto ink = [&](int x, int y) { return pixels[(y * 128 + x) * 4] == normalTextColor.r; };
            int left = 128, right = -1, top = 128, bottom = -1;
            for (int y = 0; y < 128; ++y) for (int x = 0; x < 128; ++x) {
                if (!ink(x, y)) continue;
                left = std::min(left, x); right = std::max(right, x);
                top = std::min(top, y); bottom = std::max(bottom, y);
            }
            const int expected = int(std::lround(27 * scale));
            check(std::abs(right - left + 1 - expected) <= 1 && std::abs(bottom - top + 1 - expected) <= 1,
                  "Calendar outline occupies the whole cell");
            for (int y = top + 1; y < bottom; ++y)
                check(ink(left, y) && ink(right, y), "Calendar outline keeps both vertical sides");
            for (int x = left + 1; x < right; ++x)
                check(ink(x, top) && ink(x, bottom), "Calendar outline keeps both horizontal sides");
            check(!ink((left + right) / 2, (top + bottom) / 2), "Calendar outline leaves the center clear");
        }
        SDL_RenderSetScale(renderer, 1, 1);
        for (const int drawableWidth : {640, 960}) {
            const bool compact = drawableWidth == 640;
            const int drawableHeight = compact ? 480 : 720;
            const int mainSize = pocket::pieceRasterSize(pocket::boardSquareSize, drawableWidth, drawableHeight);
            const int detailSize = pocket::pieceRasterSize(pocket::puzzlePreviewPieceSize, drawableWidth, drawableHeight);
            check(mainSize == (compact ? 60 : 90) && detailSize == (compact ? 21 : 32),
                  "Each board uses its own raster size for the drawable");
            for (const char color : std::string("wb")) for (const char piece : std::string("PNBRQK")) {
                const std::string path = std::string("assets/staunty/") + color + piece + ".svg";
                for (const int size : {mainSize, detailSize}) {
                    auto* texture = loadPiece(renderer, path, size);
                    int width = 0, height = 0;
                    check(SDL_QueryTexture(texture, nullptr, nullptr, &width, &height) == 0 &&
                              width == size && height == size,
                          "Piece texture has the requested raster dimensions");
                    SDL_DestroyTexture(texture);
                }
            }
        }
        check(pocket::pieceRasterSize(pocket::boardSquareSize, 640, 720) == 90,
              "Drawable width alone does not select compact rasters");
        for (const int previewSize : {296, 259}) {
            auto* preview = SDL_CreateRGBSurfaceWithFormat(0, previewSize, previewSize, 32, SDL_PIXELFORMAT_RGBA32);
            check(preview, "Preview surface");
            auto* target = SDL_CreateSoftwareRenderer(preview);
            check(target, "Preview renderer");
            drawEmptyBoard(target, {0, 0, previewSize, previewSize});
            std::vector<unsigned char> pixels(previewSize*previewSize*4);
            check(SDL_RenderReadPixels(target, nullptr, SDL_PIXELFORMAT_RGBA32, pixels.data(), previewSize*4) == 0,
                  "Read empty detail board");
            for (int y = 0; y < previewSize; ++y) for (int x = 0; x < previewSize; ++x) {
                const int column = ((x+1)*8-1)/previewSize, row = ((y+1)*8-1)/previewSize;
                const bool light = (column+row)%2 == 0;
                const auto* pixel = &pixels[(y*previewSize+x)*4];
                check(pixel[0] == (light ? 222 : 140) && pixel[1] == (light ? 227 : 162) &&
                      pixel[2] == (light ? 230 : 173), "Detail board fills its bounds in the main board colors");
            }
            const auto code = qrcodegen::QrCode::encodeText("https://lichess.org/training/mGo73", qrcodegen::QrCode::Ecc::MEDIUM);
            const int scale = previewSize/(code.getSize()+8);
            check(code.getSize() == 29 && scale == (previewSize == 259 ? 7 : 8) &&
                  (code.getSize()+8)*scale == previewSize,
                  "Normal puzzle QR fills the preview square at integer scale including its quiet zone");
            SDL_DestroyRenderer(target);
            SDL_FreeSurface(preview);
        }
        {
            const auto code = qrcodegen::QrCode::encodeText("https://lichess.org/training/mGo73", qrcodegen::QrCode::Ecc::MEDIUM);
            const int modules = code.getSize()+8;
            constexpr SDL_Rect bounds{0, 0, 128, 128};
            const int scale = bounds.w/modules, paperSize = modules*scale, margin = (bounds.w-paperSize)/2;
            SDL_SetRenderDrawColor(renderer, 90, 90, 90, 255);
            SDL_RenderClear(renderer);
            drawQrCode(renderer, code, bounds);
            std::vector<unsigned char> pixels(128*128*4);
            check(SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_RGBA32, pixels.data(), 128*4) == 0,
                  "Read QR raster");
            for (int y = 0; y < 128; ++y) for (int x = 0; x < 128; ++x) {
                const bool paper = x >= margin && x < margin+paperSize && y >= margin && y < margin+paperSize;
                const bool dark = paper && code.getModule((x-margin)/scale-4, (y-margin)/scale-4);
                const SDL_Color expected = !paper ? SDL_Color{90, 90, 90, 255} :
                    dark ? SDL_Color{0, 0, 0, 255} : SDL_Color{222, 227, 230, 255};
                const auto* pixel = &pixels[(y*128+x)*4];
                check(pixel[0] == expected.r && pixel[1] == expected.g && pixel[2] == expected.b,
                      "QR raster preserves every module, integer scale, and board-light four-module quiet zone");
            }
        }
        {
            constexpr SDL_Rect bounds{48, 48, 24, 24};
            for (const bool solved : {true, false}) for (const bool grayscale : {false, true}) {
                SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
                SDL_RenderClear(renderer);
                auto* badge = loadPiece(renderer, solved ? "assets/ui/puzzle-success.svg" : "assets/ui/puzzle-failure.svg",
                                        128, grayscale);
                SDL_SetTextureScaleMode(badge, SDL_ScaleModeLinear);
                SDL_RenderCopy(renderer, badge, nullptr, &bounds);
                SDL_DestroyTexture(badge);
                std::vector<unsigned char> pixels(128*128*4);
                check(SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_RGBA32, pixels.data(), 128*4) == 0,
                      "Read attempt outcome sigil");
                const SDL_Color expected = solved ? SDL_Color{34,172,56,255} : SDL_Color{223,83,83,255};
                int painted = 0, white = 0, colored = 0;
                for (int y = 0; y < 128; ++y) for (int x = 0; x < 128; ++x) {
                    const auto* pixel = &pixels[(y*128+x)*4];
                    if (!pixel[0] && !pixel[1] && !pixel[2]) continue;
                    ++painted;
                    check(x >= bounds.x && x < bounds.x+bounds.w && y >= bounds.y && y < bounds.y+bounds.h,
                          "Outcome sigil stays within its row bounds");
                    if (grayscale) {
                        check(pixel[0] == pixel[1] && pixel[1] == pixel[2],
                              "Unrated outcome badges have only grayscale pixels");
                        if (pixel[0] > 0 && pixel[0] < 240) ++colored;
                    } else if (pixel[0] == expected.r && pixel[1] == expected.g && pixel[2] == expected.b) ++colored;
                    if (pixel[0] > 240 && pixel[1] > 240 && pixel[2] > 240) ++white;
                }
                check(painted > 0 && colored > 100 && white > 10,
                      "Outcome badges retain a visible white glyph and colored or grayscale circle");
                check(pixels[(bounds.y*128+bounds.x)*4] == 0,
                      "Circular outcome badges retain transparent corners");
            }
        }
        {
            UiFont font;
            bool rejected = false;
            try { font.load((folder / "missing.ttf").string()); }
            catch (const std::runtime_error&) { rejected = true; }
            check(rejected, "Missing bundled font reports an error");
            font.load("assets/fonts/NotoSans-Condensed.ttf");
            check(font.width("") == 0, "Empty font measurement");
            check(font.width("iii") < font.width("WWW"), "Sidebar font is proportional");
            check(font.width("MSJ", 1) < font.width("MSJ", 2), "Calendar initials use smaller 20 px text");
            check(font.width("Rating calibration") <= 204, "Calibration fits sidebar");
            check(font.width("Correct, keep going") <= 204, "Feedback fits sidebar");
            check(font.width("Backspace: cancel") <= 204, "Desktop controls fit sidebar");
            check(font.width("SELECT: options") <= 204, "Handheld controls fit sidebar");
            check(font.width("2026-11-08  Rating: 1890  Rated puzzles: 4/6  Best streak: 24 (all-time best)", 2) <= pocket::logicalScreenWidth-96,
                  "Selected calendar day details fit on a single body-size line");
            for (const auto* hints : {
                    "Backspace: back  Tab: puzzle  PgUp/PgDn: tabs  Arrows: select day  X: All activity",
                    "Backspace: back  Tab: puzzle  PgUp/PgDn: tabs  Left/Right: change period",
                    "B: back  SELECT: puzzle  L/R: tabs  D-pad: select day  X: All activity",
                    "B: back  SELECT: puzzle  L/R: tabs  D-pad Left/Right: change period",
                    "Backspace: back  Tab: puzzle  PgUp/PgDn: tabs  Up/Down: 1  Left/Right: 12  Enter: view",
                    "B: back  SELECT: puzzle  L/R: tabs  Up/Down: 1  Left/Right: 12  A: view"}) {
                check(font.width(hints, 2) <= pocket::logicalScreenWidth-96,
                      "Longest Activity footers fit on one line at the shared bottom-navigation text size");
            }
            check(font.width("ii\nWWW") == font.width("WWW"), "Multiline measurement uses widest line");
            check(font.width("Options", 4) > font.width("Options", 3) &&
                  font.width("Options", 3) > font.width("Options", 2),
                  "Headings and rows remain larger than 24 px body text");
            check(font.width("Practice mode: Regular practice", 3) <= 816,
                  "Options row fits at the larger font size");
            check(font.width("Puzzle streak ended!", 3) <= 500,
                  "The shared streak result title fits the modal");
            for (const auto* message : {"New daily best!", "New 7-day best!", "New 30-day best!",
                                        "New 365-day best!", "New all-time best!"}) {
                check(font.width(std::string("Score: 149 (") + message + ")", 2) <= 500,
                      "Streak score and congratulations fit together on one line");
            }
            const auto width = font.width("Puzzle Rating 1500");
            for (const float scale : {1.0f, 2.0f / 3.0f, 1.0f}) {
                SDL_RenderSetScale(renderer, scale, scale);
                font.prepare(renderer);
                SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
                SDL_RenderClear(renderer);
                font.draw(renderer, 0, 0, "Rating\n1500", ratingGainGreen);
                std::vector<unsigned char> pixels(128 * 128 * 4);
                check(SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_RGBA32,
                                          pixels.data(), 128 * 4) == 0, "Read sidebar font");
                int colored = 0, antialiased = 0;
                for (size_t i = 0; i < pixels.size(); i += 4) {
                    if (pixels[i + 1] > 0) ++colored;
                    if (pixels[i + 1] > 0 && pixels[i + 1] < ratingGainGreen.g) ++antialiased;
                    check(pixels[i + 1] >= pixels[i] && pixels[i + 1] >= pixels[i + 2],
                          "Font tint keeps the positive adjustment green");
                }
                check(colored > 50 && antialiased > 20, "Native-size antialiased glyphs render at 720p and 480p scales");
                check(font.width("Puzzle Rating 1500") == width, "Wrapping is independent of drawable scale");
                for (const int lineHeight : {0, compactSidebarLineHeight}) {
                    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
                    SDL_RenderClear(renderer);
                    font.draw(renderer, 8, 16, "H\nH", normalTextColor, 2, lineHeight);
                    check(SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_RGBA32,
                                              pixels.data(), 128 * 4) == 0, "Read multiline font spacing");
                    std::vector<int> starts;
                    bool previous = false;
                    for (int y = 0; y < 128; ++y) {
                        bool ink = false;
                        for (int x = 0; x < 128; ++x) ink = ink || pixels[(y * 128 + x) * 4] != 0;
                        if (ink && !previous) starts.push_back(y);
                        previous = ink;
                    }
                    const int expected = int(std::lround((lineHeight ? lineHeight : 26) * scale));
                    check(starts.size() == 2 && std::abs(starts[1] - starts[0] - expected) <= 1,
                          "Body baselines advance by 26 px, or 24 px for compact sidebar controls, scaled to output");
                }
                for (const auto* label : {"Hint", "Stay here", "New streak"}) {
                    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
                    SDL_RenderClear(renderer);
                    const SDL_Rect button{4, 28, 120, 52};
                    font.drawCentered(renderer, button, label);
                    check(SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_RGBA32,
                                              pixels.data(), 128 * 4) == 0, "Read centered modal label");
                    int left = 128, right = -1, top = 128, bottom = -1;
                    for (int y = 0; y < 128; ++y) for (int x = 0; x < 128; ++x) {
                        if (pixels[(y * 128 + x) * 4] < 32) continue;
                        left = std::min(left, x); right = std::max(right, x);
                        top = std::min(top, y); bottom = std::max(bottom, y);
                    }
                    check(right >= left && std::abs((left+right)/2.0f - 64*scale) <= 2 &&
                          std::abs((top+bottom)/2.0f - 54*scale) <= 2,
                          "Modal labels are centered horizontally and vertically at each output scale");
                }
                font.prepare(renderer); // Repeated preparation reuses the atlas.
                for (const int size : {1, 3, 4, 2, 1, 3, 4, 2}) {
                    font.draw(renderer, 0, 0, "Options", normalTextColor, size);
                    check(font.width("Options", size) > 0, "Body, row and heading atlases coexist across resizes");
                }
            }
            font.reset();
        }
        for (const auto& source : {"assets/staunty/wP.svg", "assets/ui/fire.svg", "assets/ui/mate.svg", "assets/ui/check.svg"}) {
            for (const bool gray : {false, true}) {
                const int size = std::string(source).find("staunty") != std::string::npos ? 90 : 128;
                const auto pixels = svgPixels(source, size, gray);
                if (std::string(source) == "assets/ui/check.svg" && !gray) {
                    auto channel = [&](int x, int y, int c) { return pixels[(y * size + x) * 4 + c]; };
                    check(channel(64, 64, 0) >= 250 && channel(64, 64, 1) == 0 &&
                          std::abs(int(channel(64, 64, 3)) - 191) <= 1,
                          "Check halo has a softened 75%-opacity red center");
                    check(channel(64, 4, 3) > 0 && channel(64, 4, 3) < channel(64, 40, 3),
                          "Check halo fades toward the square edges");
                    check(std::abs(int(channel(116, 64, 0)) - 231) <= 2 &&
                          channel(116, 64, 1) == 0 && channel(116, 64, 2) == 0 &&
                          channel(116, 64, 3) >= 82 && channel(116, 64, 3) <= 105,
                          "Check halo retains CSS premultiplied red through the softened fade instead of darkening");
                    check(channel(0, 0, 3) == 0 && channel(127, 127, 3) == 0,
                          "Check halo leaves the square corners transparent");
                }
                if (std::string(source) == "assets/ui/mate.svg" && !gray) {
                    size_t red = 0, white = 0;
                    for (size_t i = 0; i < pixels.size(); i += 4) {
                        if (pixels[i+3] < 240) continue;
                        if (pixels[i] == 223 && pixels[i+1] == 83 && pixels[i+2] == 83) ++red;
                        if (pixels[i] == 255 && pixels[i+1] == 255 && pixels[i+2] == 255) ++white;
                    }
                    check(red > 3000 && white > 500, "Mate badge rasterizes its red circle and white hash");
                }
                const auto path = folder / fs::path(source).filename();
                const auto raster = path.string() + "." + std::to_string(size) + (gray ? ".gray.rgba" : ".rgba");
                { std::ofstream file(raster, std::ios::binary);
                  file.write(reinterpret_cast<const char*>(pixels.data()), pixels.size()); }
                // No SVG exists at this path: success proves the runtime uses the raster.
                auto* cached = loadPiece(renderer, path.string(), size, gray);
                auto* fallback = loadPiece(renderer, source, size, gray);
                auto read = [&](SDL_Texture* texture) {
                    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
                    SDL_RenderClear(renderer);
                    const SDL_Rect destination{0, 0, size, size};
                    check(SDL_RenderCopy(renderer, texture, nullptr, &destination) == 0, "Draw texture");
                    std::vector<unsigned char> result(128 * 128 * 4);
                    check(SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_RGBA32, result.data(), 128 * 4) == 0, "Read texture");
                    return result;
                };
                check(read(cached) == read(fallback), "Raster and SVG presentation must match exactly");
                SDL_DestroyTexture(cached); SDL_DestroyTexture(fallback);
                { std::ofstream file(raster, std::ios::binary | std::ios::trunc); file << "bad"; }
                bool rejected = false;
                try { auto* invalid = loadPiece(renderer, path.string(), size, gray); SDL_DestroyTexture(invalid); }
                catch (const std::runtime_error&) { rejected = true; }
                check(rejected, "Malformed raster must fail safely");
                fs::remove(raster);
            }
        }
        // Compare batched gradient spans with the original per-pixel renderer,
        // including alpha blending, gaps, a flat series and isolated columns.
        for (int shape = 0; shape < 4; ++shape) {
            constexpr int left = 10, top = 16, bottom = 100;
            std::vector<int> columnTops(100);
            for (size_t x = 0; x < columnTops.size(); ++x) {
                columnTops[x] = shape == 0 ? 40 : top + int((x * 17) % 85);
                if ((shape == 1 && x >= 30 && x <= 70) ||
                    (shape == 2 && x % 7 != 0) || shape == 3) columnTops[x] = bottom + 1;
            }
            auto renderFill = [&](bool batched) {
                SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
                SDL_SetRenderDrawColor(renderer, 24, 34, 46, 255);
                SDL_RenderClear(renderer);
                SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
                if (batched) drawRatingTrendFill(renderer, left, top, bottom, columnTops);
                else {
                    for (size_t x = 0; x < columnTops.size(); ++x) {
                        for (int y = columnTops[x]; y <= bottom; ++y) {
                            const double fade = double(bottom-y)/(bottom-top);
                            SDL_SetRenderDrawColor(renderer, 50, Uint8(100+100*fade), 190, Uint8(12+90*fade));
                            SDL_RenderDrawPoint(renderer, left+int(x), y);
                        }
                    }
                }
                std::vector<unsigned char> result(128 * 128 * 4);
                check(SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_RGBA32, result.data(), 128 * 4) == 0,
                      "Read trend gradient");
                return result;
            };
            check(renderFill(true) == renderFill(false), "Batched trend fill must preserve every blended pixel");
        }
        {
            constexpr SDL_Rect bounds{10, 16, 100, 85};
            const SDL_FPoint start{20, 30}, join{40, 30}, end{60, 50}, isolated{90, 40};
            SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            drawRatingTrendStroke(renderer, bounds, {{start, join}, {join, end}, {isolated, isolated}});
            std::vector<unsigned char> pixels(bounds.w * bounds.h * 4);
            check(SDL_RenderReadPixels(renderer, &bounds, SDL_PIXELFORMAT_RGBA32, pixels.data(), bounds.w * 4) == 0,
                  "Read trend stroke");
            const auto green = [&](int x, int y) { return pixels[((y - bounds.y) * bounds.w + x - bounds.x) * 4 + 1]; };
            check(green(30, 30) == ratingGraphColor.g && green(40, 30) == ratingGraphColor.g &&
                      green(50, 40) == ratingGraphColor.g,
                  "Trend stroke passes through raw values and their connecting segments");
            check(green(30, 31) > 0 && green(30, 31) < ratingGraphColor.g && green(30, 32) == 0,
                  "Trend stroke has soft edges and no marker on connected days");
            check(green(75, 45) == 0 && green(90, 41) == ratingGraphColor.g,
                  "Trend stroke preserves gaps and marks isolated days");
        }
        {
            StaticLayer layer;
            const SDL_Rect bounds{10, 16, 100, 85};
            int paints = 0;
            auto paint = [&](SDL_Renderer* target) {
                ++paints;
                SDL_SetRenderDrawColor(target, 24, 34, 46, 255);
                SDL_RenderFillRect(target, &bounds);
                SDL_SetRenderDrawBlendMode(target, SDL_BLENDMODE_BLEND);
                drawRatingTrendFill(target, bounds.x, bounds.y, 100, std::vector<int>(100, 40));
            };
            auto read = [&] {
                std::vector<unsigned char> result(bounds.w * bounds.h * 4);
                check(SDL_RenderReadPixels(renderer, &bounds, SDL_PIXELFORMAT_RGBA32, result.data(), bounds.w*4) == 0,
                      "Read cached chart");
                return result;
            };
            paint(renderer);
            const auto direct = read();
            paints = 0;
            check(layer.draw(renderer, bounds, paint), "Build static chart cache");
            check(read() == direct, "Cached static chart matches direct rendering");
            SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
            SDL_RenderFillRect(renderer, &bounds); // Stand-in for a previous selected marker.
            check(layer.draw(renderer, bounds, paint), "Reuse cached chart");
            check(paints == 1 && read() == direct, "Selection redraw restores background without repainting chart");
            layer.reset();
            check(layer.draw(renderer, bounds, paint) && paints == 2, "Invalidating chart rebuilds the layer once");
        }
        SDL_DestroyRenderer(renderer); SDL_FreeSurface(surface); SDL_Quit();
        fs::remove(folder);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        SDL_Quit();
        return 1;
    }
}
