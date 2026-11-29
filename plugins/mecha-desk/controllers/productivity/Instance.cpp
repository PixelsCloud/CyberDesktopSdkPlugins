#include <memory>

#include "plugins/mecha-desk/controllers/productivity/Productivity.h"
#include "plugins/productivity-suite/HolidayCountdown.h"

namespace aeris_productivity {
namespace {
std::unique_ptr<productivity::themed::View> makeView() {
    return std::make_unique<Renderer>();
}
}  // namespace

CdResult create(Spec spec, const CdCreateContext* context, CdInstanceApi* out, uint32_t size, bool automaticHoliday) {
    return productivity::themed::create(spec, context, out, size, makeView, nullptr,
                                        automaticHoliday ? productivity::resolveHoliday : nullptr);
}
}  // namespace aeris_productivity
