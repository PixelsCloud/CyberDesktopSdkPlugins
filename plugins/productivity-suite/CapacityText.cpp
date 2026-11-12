#include "plugins/productivity-suite/CapacityText.h"

#include <cwchar>

namespace productivity {
std::wstring capacityText(uint64_t bytes, bool rate) {
    const wchar_t* units[]{rate ? L"B/s" : L"B", rate ? L"KB/s" : L"KB", rate ? L"MB/s" : L"MB", rate ? L"GB/s" : L"GB",
                           L"TB"};
    double amount = double(bytes);
    int i = 0;
    while (amount >= 1024 && i < 4) {
        amount /= 1024;
        ++i;
    }
    wchar_t result[64]{};
    swprintf_s(result, L"%.*f %s", amount < 10 && i ? 2 : amount < 100 && i ? 1 : 0, amount, units[i]);
    return result;
}

}  // namespace productivity
