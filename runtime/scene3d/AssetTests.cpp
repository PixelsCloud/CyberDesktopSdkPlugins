#include "runtime/scene3d/AssetTests.h"

#include <DiligentTools/ThirdParty/tinygltf/tiny_gltf.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <QColor>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QThread>
#include <algorithm>
#include <array>
#include <cstring>
#include <sstream>
#include <stdexcept>
#include <vector>

#include "runtime/scene3d/Assets.h"
#include "runtime/scene3d/Engine.h"

namespace {
using Microsoft::WRL::ComPtr;

void require(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

tinygltf::Model builtin(const std::string& kind) {
    const auto bytes = cd::scene3d::createBuiltinAsset(kind);
    tinygltf::TinyGLTF loader;
    tinygltf::Model model;
    std::string error, warning;
    require(loader.LoadBinaryFromMemory(&model, &error, &warning, bytes.data(), unsigned(bytes.size())),
            "Fixture import failed");
    return model;
}

QString write(tinygltf::Model& model, const QDir& output, const char* name) {
    std::ostringstream encoded(std::ios::binary);
    tinygltf::TinyGLTF writer;
    require(writer.WriteGltfSceneToStream(&model, encoded, false, true), "Fixture serialization failed");
    const auto bytes = encoded.str();
    const auto path = output.filePath(QString::fromUtf8(name) + ".glb");
    QFile file(path);
    require(file.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
                file.write(bytes.data(), bytes.size()) == qint64(bytes.size()),
            "Fixture write failed");
    return path;
}

int accessor(tinygltf::Model& model, const std::vector<float>& data, int type, size_t count) {
    auto& bytes = model.buffers[0].data;
    while (bytes.size() % 4) {
        bytes.push_back(0);
    }
    tinygltf::BufferView view;
    view.buffer = 0;
    view.byteOffset = bytes.size();
    view.byteLength = data.size() * sizeof(float);
    const auto old = bytes.size();
    bytes.resize(old + view.byteLength);
    std::memcpy(bytes.data() + old, data.data(), view.byteLength);
    model.bufferViews.push_back(view);
    tinygltf::Accessor value;
    value.bufferView = int(model.bufferViews.size() - 1);
    value.count = count;
    value.type = type;
    value.componentType = TINYGLTF_COMPONENT_TYPE_FLOAT;
    model.accessors.push_back(value);
    return int(model.accessors.size() - 1);
}

QImage capture(cd::scene3d::Engine& engine) {
    D3D11_TEXTURE2D_DESC description{};
    engine.output()->GetDesc(&description);
    description.BindFlags = description.MiscFlags = 0;
    description.Usage = D3D11_USAGE_STAGING;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    require(SUCCEEDED(engine.device()->CreateTexture2D(&description, nullptr, &staging)),
            "Fixture readback allocation failed");
    engine.context()->CopyResource(staging.Get(), engine.output());
    engine.context()->Flush();
    D3D11_MAPPED_SUBRESOURCE mapped{};
    QElapsedTimer clock;
    clock.start();
    for (;;) {
        const auto result =
            engine.context()->Map(staging.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
        if (result == S_OK) {
            break;
        }
        require(result == DXGI_ERROR_WAS_STILL_DRAWING && clock.elapsed() < 5000, "Fixture readback timed out");
        QThread::msleep(1);
    }
    QImage image(description.Width, description.Height, QImage::Format_ARGB32_Premultiplied);
    for (unsigned y = 0; y < description.Height; ++y) {
        std::memcpy(image.scanLine(y), static_cast<const char*>(mapped.pData) + y * mapped.RowPitch,
                    description.Width * 4);
    }
    engine.context()->Unmap(staging.Get(), 0);
    return image;
}

unsigned difference(const QImage& a, const QImage& b) {
    unsigned count = 0;
    for (int y = 0; y < a.height(); ++y) {
        const auto* first = reinterpret_cast<const QRgb*>(a.constScanLine(y));
        const auto* second = reinterpret_cast<const QRgb*>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            count += first[x] != second[x];
        }
    }
    return count;
}
}  // namespace

QJsonObject scene3dAssetTests(const QDir& output) {
    ComPtr<IDXGIFactory1> factory;
    ComPtr<IDXGIAdapter1> adapter;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) && SUCCEEDED(factory->EnumAdapters1(0, &adapter)),
            "Fixture adapter unavailable");
    DXGI_ADAPTER_DESC1 hardware{};
    require(SUCCEEDED(adapter->GetDesc1(&hardware)), "Fixture adapter description unavailable");
    const QJsonObject options{{"diagnostics", true}, {"ibl", true}, {"shadows", true}};
    auto render = [&](const QString& path, double seconds = 0., const QJsonObject& settings = QJsonObject{}) {
        cd::scene3d::Engine engine(384, 384, hardware.AdapterLuid.LowPart, hardware.AdapterLuid.HighPart, 192ull << 20,
                                   path, {}, settings.isEmpty() ? options : settings);
        engine.render(seconds);
        return capture(engine);
    };
    QJsonObject report;
    auto textured = builtin("orbit");
    QImage texture(64, 64, QImage::Format_RGBA8888);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            texture.setPixelColor(x, y, x < 24 ? QColor(245, 80, 35, y < 32 ? 0 : 255) : QColor(30, 200, 190, 255));
        }
    }
    require(texture.save(output.filePath("fixture-albedo.png")), "Cannot write texture fixture");
    tinygltf::Image image;
    image.uri = "fixture-albedo.png";
    textured.images.push_back(image);
    tinygltf::Texture map;
    map.source = 0;
    textured.textures.push_back(map);
    auto& material = textured.materials[0];
    material.pbrMetallicRoughness.baseColorFactor = {1, 1, 1, .65};
    material.pbrMetallicRoughness.baseColorTexture.index = 0;
    material.alphaMode = "BLEND";
    const auto blend = render(write(textured, output, "textured-blend"));
    require(blend.save(output.filePath("textured-blend.png")), "Cannot save texture result");
    unsigned intermediate = 0;
    for (int y = 0; y < blend.height(); ++y) {
        const auto* pixels = reinterpret_cast<const QRgb*>(blend.constScanLine(y));
        for (int x = 0; x < blend.width(); ++x) {
            const auto pixel = pixels[x];
            intermediate += qAlpha(pixel) > 0 && qAlpha(pixel) < 254;
            require(qRed(pixel) <= qAlpha(pixel) && qGreen(pixel) <= qAlpha(pixel) && qBlue(pixel) <= qAlpha(pixel),
                    "BLEND material violated premultiplied output");
        }
    }
    require(intermediate > 500, "glTF BLEND did not preserve transparency");
    material.alphaMode = "MASK";
    material.alphaCutoff = .5;
    const auto mask = render(write(textured, output, "textured-mask"));
    require(difference(mask, blend) > 500, "glTF MASK and BLEND rendered identically");
    require(mask.save(output.filePath("textured-mask.png")), "Cannot save mask result");
    material.pbrMetallicRoughness.baseColorTexture.extensions["KHR_texture_transform"] =
        tinygltf::Value(tinygltf::Value::Object{
            {"offset", tinygltf::Value(tinygltf::Value::Array{tinygltf::Value(.3), tinygltf::Value(.2)})},
            {"rotation", tinygltf::Value(.7)}});
    textured.extensionsUsed.push_back("KHR_texture_transform");
    const auto transformed = render(write(textured, output, "texture-transform"));
    require(difference(transformed, mask) > 100, "Texture transform was ignored");
    report["texture_transform_changed_pixels"] = int(difference(transformed, mask));
    report["blend_intermediate_pixels"] = int(intermediate);
    QImage normal(64, 64, QImage::Format_RGBA8888);
    normal.fill(QColor(128, 128, 255));
    require(normal.save(output.filePath("fixture-normal.png")), "Cannot save normal map fixture");
    tinygltf::Image normalImage;
    normalImage.uri = "fixture-normal.png";
    textured.images.push_back(normalImage);
    tinygltf::Texture normalMap;
    normalMap.source = 1;
    textured.textures.push_back(normalMap);
    textured.materials[0].normalTexture.index = 1;
    const auto normalPath = write(textured, output, "normal-map");
    const auto neutral = render(normalPath);
    normal.fill(QColor(215, 128, 220));
    require(normal.save(output.filePath("fixture-normal.png")), "Cannot replace normal map fixture");
    const auto bent = render(normalPath);
    require(difference(neutral, bent) > 100, "PBR normal map did not affect lighting");
    report["normal_map_changed_pixels"] = int(difference(neutral, bent));
    QImage highPrecision(64, 64, QImage::Format_RGBA64);
    highPrecision.fill(QColor(128, 128, 255));
    require(highPrecision.save(output.filePath("fixture-normal.png")), "Cannot write 16-bit PNG fixture");
    const auto highPrecisionFrame = render(normalPath);
    require(difference(neutral, highPrecisionFrame) < 100,
            "16-bit PNG normalization changed the normal map unexpectedly");
    report["png16_imported"] = true;
    auto unlit = builtin("orbit");
    for (auto& entry : unlit.materials) {
        entry.extensions["KHR_materials_unlit"] = tinygltf::Value(tinygltf::Value::Object{});
    }
    unlit.extensionsUsed.push_back("KHR_materials_unlit");
    const auto unlitPath = write(unlit, output, "unlit-material");
    auto noIbl = options;
    noIbl["ibl"] = false;
    noIbl["shadows"] = false;
    const auto unlitLit = render(unlitPath);
    const auto unlitDark = render(unlitPath, 0, noIbl);
    require(difference(unlitLit, unlitDark) == 0, "Unlit materials incorrectly respond to lighting");
    report["unlit_unchanged"] = true;

    auto cubic = builtin("orbit");
    auto& sampler = cubic.animations[0].samplers[0];
    sampler.input = accessor(cubic, {0, 1, 2}, TINYGLTF_TYPE_SCALAR, 3);
    sampler.output = accessor(cubic, {0, 0,          0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, .70710678f,
                                      0, .70710678f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0},
                              TINYGLTF_TYPE_VEC4, 9);
    sampler.interpolation = "CUBICSPLINE";
    const auto cubicPath = write(cubic, output, "cubic-rotation");
    const auto cubicFirst = render(cubicPath);
    const auto cubicMoved = render(cubicPath, .7);
    require(difference(cubicFirst, cubicMoved) > 100, "CUBICSPLINE geometry did not animate");
    report["cubic_changed_pixels"] = int(difference(cubicFirst, cubicMoved));

    auto morph = builtin("morph");
    morph.animations.clear();
    auto extra = morph.nodes[1];
    morph.nodes[1].translation = {-.55, 0, 0};
    morph.nodes[1].weights = {0};
    extra.translation = {.55, 0, 0};
    extra.weights = {1};
    const auto duplicate = int(morph.nodes.size());
    morph.nodes.push_back(extra);
    morph.nodes[0].children.push_back(duplicate);
    const auto instances = render(write(morph, output, "morph-instances"));
    morph.nodes[duplicate].weights = {0};
    const auto flat = render(write(morph, output, "morph-instances-zero"));
    require(difference(instances, flat) > 100, "Instanced meshes lost independent morph weights");
    report["morph_instance_changed_pixels"] = int(difference(instances, flat));
    require(instances.save(output.filePath("morph-instances.png")), "Cannot save morph instances");

    QJsonArray rejected;
    for (const auto* fault : {"cycle", "accessor", "position", "joints", "extension"}) {
        auto invalid = builtin("skin");
        if (std::strcmp(fault, "cycle") == 0) {
            invalid.nodes[0].children.push_back(0);
        } else if (std::strcmp(fault, "accessor") == 0) {
            invalid.accessors[0].count = 0x7fffffffu;
        } else if (std::strcmp(fault, "position") == 0) {
            invalid.accessors[invalid.meshes[0].primitives[0].attributes["POSITION"]].type = TINYGLTF_TYPE_VEC2;
        } else if (std::strcmp(fault, "joints") == 0) {
            invalid.skins[0].joints = {0};
        } else {
            invalid.extensionsRequired.push_back("Unsupported_Required_Extension");
        }
        bool failed = false;
        try {
            cd::scene3d::Assets asset(write(invalid, output, fault), 256);
        } catch (const std::exception&) {
            failed = true;
        }
        require(failed, "Invalid glTF fixture was accepted");
        rejected.append(fault);
    }
    report["rejected"] = rejected;
    return report;
}
