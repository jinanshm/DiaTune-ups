#include "Library.h"
#include "../Common/Platform.h"

namespace SL {

std::vector<RowEntry> BuildDateSections(const std::vector<LibraryFile>& files) {
    std::vector<RowEntry> rows;
    std::wstring prev;
    for (const auto& file : files) {
        std::wstring heading = FormatDateHeading(file.date);
        if (heading != prev) {
            RowEntry hdr;
            hdr.isHeader = true;
            hdr.headerText = heading;
            rows.push_back(std::move(hdr));
            prev = heading;
        }
        RowEntry item;
        item.isHeader = false;
        item.file = file;
        rows.push_back(std::move(item));
    }
    return rows;
}

} // namespace SL
