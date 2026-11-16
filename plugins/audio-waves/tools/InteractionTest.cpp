#include <filesystem>
#include <iostream>
#include <stdexcept>

#include "tools/Runtime.h"

namespace {
void require(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}
}  // namespace

int main(int argc, char** argv) try {
    require(argc == 2, "Plugin directory required");
    const auto root = std::filesystem::absolute(cdsdk::utf8Path(argv[1]));
    cdsdk::pb::PluginDescriptor descriptor;
    cdsdk::Error error;
    require(cdsdk::loadDirectoryDescriptor(root, &descriptor, &error), "Descriptor unavailable");
    cdsdk::NativeModule module;
    require(module.open(root, descriptor, &error), "Audio wave DLL unavailable");
    cdsdk::NativeInstance instance;
    require(instance.create(module, root, "audio-wave-gesture-test", &error), "Audio wave instance unavailable");
    const auto input = [&](uint32_t kind, uint32_t modifiers = 0, uint32_t buttons = CD_BUTTON_LEFT) {
        instance.input(CdInput{sizeof(CdInput), kind, buttons, modifiers, 120, 120, 0});
    };
    input(CD_INPUT_PRESS);
    require(!instance.host.captured, "Plain left press stole the desktop tile drag");
    input(CD_INPUT_MOVE);
    require(!instance.host.captured, "Ordinary tile movement entered scene rotation");
    input(CD_INPUT_CANCEL, 0, 0);
    input(CD_INPUT_PRESS, CD_MOD_SHIFT);
    require(instance.host.captured, "Shift left press did not capture scene rotation");
    input(CD_INPUT_MOVE, 0);
    require(instance.host.captured, "Releasing Shift during a captured drag lost the gesture");
    input(CD_INPUT_RELEASE, 0, 0);
    require(!instance.host.captured, "Scene release retained pointer capture");
    input(CD_INPUT_PRESS, CD_MOD_SHIFT);
    input(CD_INPUT_CANCEL, 0, 0);
    require(!instance.host.captured, "Scene cancellation retained capture");
    input(CD_INPUT_PRESS, CD_MOD_SHIFT);
    instance.pause(true);
    require(!instance.host.captured, "Pause retained a captured scene gesture");
    instance.pause(false);
    input(CD_INPUT_PRESS);
    require(!instance.host.captured, "Resumed audio-wave stole ordinary tile dragging");
    std::cout << "PASS: ordinary tile drag, Shift rotation, modifier release, cancel and pause\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
