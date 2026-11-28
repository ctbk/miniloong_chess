#pragma once
#include "text_layout.hpp"
#include <algorithm>
#include <cctype>
#include <sstream>
#include <string>
#include <vector>
#include <utility>

namespace pocket {
inline bool hiddenCompletionTheme(const std::string& tag) {
    return tag == "mate" || tag == "oneMove" || tag == "short" || tag == "long" || tag == "veryLong" ||
           tag == "mateIn1" || tag == "mateIn2" || tag == "mateIn3" || tag == "mateIn4" || tag == "mateIn5";
}
inline std::vector<std::string> themeLabels(const std::string& themes, bool filterCompletion = false) {
    std::vector<std::string> labels;
    std::istringstream input(themes);
    for (std::string tag; input >> tag;) {
        if (filterCompletion && hiddenCompletionTheme(tag))
            continue;
        std::string label;
        for (size_t i = 0; i < tag.size(); ++i) {
            const auto c = static_cast<unsigned char>(tag[i]);
            if (i && (std::isupper(c) || (std::isdigit(c) && !std::isdigit(static_cast<unsigned char>(tag[i - 1])))))
                label += ' ';
            // The bundled bitmap font accepts printable ASCII only. Keep
            // unsupported metadata visible as '?' rather than indexing outside it.
            label += c < 32 || c > 126 ? '?' : static_cast<char>(std::tolower(c));
        }
        label.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(label.front())));
        labels.push_back(std::move(label));
    }
    return labels;
}
template <typename Measure>
inline std::vector<std::string> wrapThemeLabel(const std::string& label, Measure measure, int width) {
    std::vector<std::string> lines;
    std::istringstream words(label);
    std::string line;
    for (std::string word; words >> word;) {
        if (!line.empty() && measure(line + " " + word) > width) {
            lines.push_back(std::move(line));
            line.clear();
        }
        if (!line.empty())
            line += ' ';
        for (char c : word) {
            if (!line.empty() && measure(line + c) > width) {
                lines.push_back(std::move(line));
                line.clear();
            }
            line += c;
        }
    }
    if (!line.empty())
        lines.push_back(std::move(line));
    return lines;
}
inline constexpr int sidebarThemeLineHeight = normalTextLineHeight;
inline constexpr int sidebarThemesTop = 156;
inline constexpr int sidebarCompletedFeedbackTop = 408, sidebarControlsTop = 498;
inline constexpr size_t sidebarThemeLineLimit =
    (sidebarCompletedFeedbackTop - sidebarThemesTop - 12) / sidebarThemeLineHeight;
struct ThemeList {
    std::vector<std::string> lines;
    size_t count = 0;
    int bottom = sidebarThemesTop;
};
template <typename Measure> inline ThemeList themeList(const std::string& themes, Measure measure, int width = 204) {
    const auto labels = themeLabels(themes, true);
    ThemeList list;
    std::string combined;
    for (const auto& label : labels) {
        const auto candidate = combined + (combined.empty() ? "" : ", ") + label;
        auto lines = wrapThemeLabel(candidate, measure, width);
        if (lines.size() > sidebarThemeLineLimit)
            break;
        combined = candidate;
        list.lines = std::move(lines);
        ++list.count;
    }
    list.bottom += static_cast<int>(list.lines.size()) * sidebarThemeLineHeight;
    return list;
}
} // namespace pocket
