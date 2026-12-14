#include <Windows.h>
#include <oleauto.h>
#include <uiautomation.h>
#include <wrl/implements.h>

#include <cstdio>

#include "libraries/cyberlyrics/src/KugouSeek.h"

namespace {
using cyberlyrics::windowsmedia::progressSliderCount;
using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::Make;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;

class ElementArray final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IUIAutomationElementArray> {
public:
    HRESULT STDMETHODCALLTYPE get_Length(int* length) override {
        ++lengthCalls;
        *length = count;
        return lengthResult;
    }

    HRESULT STDMETHODCALLTYPE GetElement(int, IUIAutomationElement**) override {
        return E_NOTIMPL;
    }

    int count = 2;
    int lengthCalls = 0;
    HRESULT lengthResult = S_OK;
};
}  // namespace

int main() {
    int failures = 0;
    const auto check = [&](bool passed, const char* name) {
        std::printf("%s %s\n", passed ? "PASS" : "FAIL", name);
        failures += !passed;
    };

    check(progressSliderCount(S_OK, nullptr) == 0, "successful UI Automation search without an array");
    check(progressSliderCount(S_FALSE, nullptr) == 0, "non-error UI Automation search without an array");

    const auto array = Make<ElementArray>();
    if (!array) {
        return 1;
    }
    check(progressSliderCount(E_FAIL, array.Get()) == 0 && array->lengthCalls == 0,
          "failed search never reads the returned array");
    check(progressSliderCount(S_OK, array.Get()) == 2 && array->lengthCalls == 1, "valid array remains usable");
    array->count = 100;
    check(progressSliderCount(S_OK, array.Get()) == 32, "search keeps the existing inspection limit");
    array->lengthResult = UIA_E_ELEMENTNOTAVAILABLE;
    check(progressSliderCount(S_OK, array.Get()) == 0, "array disappearing during the query is ignored");
    return failures ? 1 : 0;
}
