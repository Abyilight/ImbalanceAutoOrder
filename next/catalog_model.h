#pragma once
#include <string>
#include <vector>

// Offline reference only. No dependencies on the order engine or the scanner.
// Keep native class formats verbatim, including unexpanded side placeholders.
namespace catalog_model {
struct Row {
    int market, gateway, destination, id;
    std::wstring code, market_name, gateway_name, destination_name, sides, kind, tif, format;
};

namespace detail {
struct Link {
    int market,gateway,destination;
    const wchar_t *code,*market_name,*gateway_name,*destination_name,*sides;
};
struct ClassInfo {
    int gateway,destination,id;
    const wchar_t *kind,*tif,*format;
};
#include "catalog_data.inc"
} // namespace detail

inline const std::vector<Row>& rows() {
    static const auto snapshot=[] {
        std::vector<Row> result;
        result.reserve(detail::row_count);
        // A destination identifier is not globally unique. Join by (G,D).
        // Multiple class IDs may share a label: do not collapse their rows.
        for (const auto& link:detail::links) {
            for (const auto& item:detail::classes) {
                if (link.gateway!=item.gateway || link.destination!=item.destination) continue;
                result.push_back({link.market,link.gateway,link.destination,item.id,link.code,
                    link.market_name,link.gateway_name,link.destination_name,link.sides,item.kind,item.tif,item.format});
            }
        }
        return result;
    }();
    return snapshot;
}
} // namespace catalog_model
