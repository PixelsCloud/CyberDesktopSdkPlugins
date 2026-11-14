#include <d3d11_1.h>
#include <d3d11sdklayers.h>
#include <dxgi1_2.h>
#include <psapi.h>
#include <wrl/client.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "runtime/scene3d/probe/Renderer.h"

namespace {

using cd::scene3d::probe::Renderer;
using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;
constexpr std::uint32_t kEdge = 512;
constexpr int kTimingSamples = 64;

QJsonArray debugErrors(ID3D11Device& device);

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

double elapsedMs(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

std::uint64_t privateBytes() {
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    require(GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                                 sizeof(counters)) != FALSE,
            "Process memory measurement failed");
    return counters.PrivateUsage;
}

template <typename T>
T waitQuery(ID3D11DeviceContext* context, ID3D11Query* query) {
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    T data{};
    while (Clock::now() < deadline) {
        const HRESULT result = context->GetData(query, &data, sizeof(data), D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if (result == S_OK) {
            return data;
        }
        require(result == S_FALSE, "GPU query failed");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    throw std::runtime_error("GPU query exceeded the probe deadline");
}

// Explicit qualification readback only. Never used by the future display path.
QImage readback(ID3D11Device& device, ID3D11DeviceContext& context, ID3D11Texture2D& texture) {
    D3D11_TEXTURE2D_DESC description{};
    texture.GetDesc(&description);
    description.Usage = D3D11_USAGE_STAGING;
    description.BindFlags = 0;
    description.MiscFlags = 0;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    require(SUCCEEDED(device.CreateTexture2D(&description, nullptr, &staging)), "Probe staging allocation failed");
    context.CopyResource(staging.Get(), &texture);
    context.Flush();
    D3D11_MAPPED_SUBRESOURCE mapped{};
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    for (;;) {
        const HRESULT result = context.Map(staging.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
        if (SUCCEEDED(result)) {
            break;
        }
        require(result == DXGI_ERROR_WAS_STILL_DRAWING, "Probe staging readback failed");
        require(Clock::now() < deadline, "Probe staging readback exceeded deadline");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    struct Unmap final {
        ID3D11DeviceContext& context;
        ID3D11Texture2D& texture;

        ~Unmap() {
            context.Unmap(&texture, 0);
        }
    } unmap{context, *staging.Get()};

    QImage result(static_cast<int>(description.Width), static_cast<int>(description.Height),
                  QImage::Format_ARGB32_Premultiplied);
    require(!result.isNull(), "Probe readback image allocation failed");
    for (UINT row = 0; row < description.Height; ++row) {
        std::memcpy(result.scanLine(static_cast<int>(row)),
                    static_cast<const std::uint8_t*>(mapped.pData) + static_cast<std::size_t>(row) * mapped.RowPitch,
                    static_cast<std::size_t>(description.Width) * 4);
    }
    return result;
}

QImage readback(Renderer& renderer) {
    return readback(*renderer.device(), *renderer.context(), *renderer.output());
}

std::uint64_t differentPixels(const QImage& first, const QImage& second) {
    require(first.size() == second.size(), "Cannot compare different output sizes");
    std::uint64_t count = 0;
    for (int y = 0; y < first.height(); ++y) {
        const auto* a = reinterpret_cast<const QRgb*>(first.constScanLine(y));
        const auto* b = reinterpret_cast<const QRgb*>(second.constScanLine(y));
        for (int x = 0; x < first.width(); ++x) {
            count += a[x] != b[x];
        }
    }
    return count;
}

QJsonObject sharedTextureRoundTrip(Renderer& renderer, const QImage& expected) {
    // Fixture only: qualify native interop before extracting the Live2D bridge.
    // This is not another production transport path.
    ComPtr<IDXGIDevice> sourceDevice;
    require(SUCCEEDED(renderer.device()->QueryInterface(IID_PPV_ARGS(&sourceDevice))), "No source DXGI device");
    ComPtr<IDXGIAdapter> adapter;
    require(SUCCEEDED(sourceDevice->GetAdapter(&adapter)), "Source adapter retrieval failed");
    ComPtr<ID3D11Device> receiverDevice;
    ComPtr<ID3D11DeviceContext> receiverContext;
    constexpr D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    const UINT flags =
        D3D11_CREATE_DEVICE_BGRA_SUPPORT | (renderer.adapter().debugLayer ? D3D11_CREATE_DEVICE_DEBUG : 0);
    require(SUCCEEDED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags, &level, 1,
                                        D3D11_SDK_VERSION, &receiverDevice, nullptr, &receiverContext)),
            "Same-adapter receiver device creation failed");
    if (renderer.adapter().debugLayer) {
        ComPtr<ID3D11InfoQueue> queue;
        require(SUCCEEDED(receiverDevice.As(&queue)) && SUCCEEDED(queue->SetMessageCountLimit(256)),
                "Could not bound the receiver debug queue");
    }
    D3D11_TEXTURE2D_DESC description{};
    renderer.output()->GetDesc(&description);
    description.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
    ComPtr<ID3D11Texture2D> shared;
    require(SUCCEEDED(renderer.device()->CreateTexture2D(&description, nullptr, &shared)),
            "Shared NT texture allocation failed");
    ComPtr<IDXGIResource1> resource;
    require(SUCCEEDED(shared.As(&resource)), "Shared texture has no DXGI resource1");

    struct CloseHandleDeleter {
        void operator()(void* handle) const {
            CloseHandle(handle);
        }
    };

    HANDLE rawHandle = nullptr;
    require(SUCCEEDED(resource->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE,
                                                   nullptr, &rawHandle)),
            "Creating the shared NT handle failed");
    const std::unique_ptr<void, CloseHandleDeleter> handle(rawHandle);
    ComPtr<ID3D11Device1> receiverDevice1;
    require(SUCCEEDED(receiverDevice.As(&receiverDevice1)), "D3D11.1 device interface is unavailable");
    ComPtr<ID3D11Texture2D> opened;
    require(SUCCEEDED(receiverDevice1->OpenSharedResource1(handle.get(), IID_PPV_ARGS(&opened))),
            "Opening the shared NT texture on receiver failed");
    ComPtr<IDXGIKeyedMutex> writer;
    ComPtr<IDXGIKeyedMutex> reader;
    require(SUCCEEDED(shared.As(&writer)) && SUCCEEDED(opened.As(&reader)), "Texture has no keyed mutex");
    require(reader->AcquireSync(1, 0) == WAIT_TIMEOUT, "Receiver could acquire an unpublished texture");
    require(writer->AcquireSync(0, 0) == S_OK, "Producer could not acquire the initial texture");
    renderer.context()->CopyResource(shared.Get(), renderer.output());
    require(SUCCEEDED(writer->ReleaseSync(1)), "Producer release failed");
    renderer.context()->Flush();

    const auto deadline = Clock::now() + std::chrono::seconds(5);
    std::uint32_t attempts = 0;
    for (;;) {
        ++attempts;
        const HRESULT acquired = reader->AcquireSync(1, 0);
        if (acquired == S_OK) {
            break;
        }
        require(acquired == WAIT_TIMEOUT && Clock::now() < deadline, "Receiver acquisition failed/timed out");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    description.MiscFlags = 0;
    ComPtr<ID3D11Texture2D> retained;
    const HRESULT allocated = receiverDevice->CreateTexture2D(&description, nullptr, &retained);
    if (SUCCEEDED(allocated)) {
        receiverContext->CopyResource(retained.Get(), opened.Get());
    }
    const HRESULT released = reader->ReleaseSync(0);
    receiverContext->Flush();
    require(SUCCEEDED(allocated) && SUCCEEDED(released), "Retained texture allocation/copy/release failed");
    const auto pixels = readback(*receiverDevice.Get(), *receiverContext.Get(), *retained.Get());
    const auto difference = differentPixels(expected, pixels);
    require(difference == 0, "Shared GPU texture output differs from producer output");
    require(receiverDevice->GetDeviceRemovedReason() == S_OK, "Receiver device was removed");
    require(debugErrors(*receiverDevice.Get()).isEmpty(), "Receiver D3D11 debug layer reported errors");
    return {{"same_hardware_adapter", true},
            {"nt_shared_handle", true},
            {"keyed_mutex_timeout_ms", 0},
            {"unpublished_frame_rejected", true},
            {"receiver_acquire_attempts", static_cast<int>(attempts)},
            {"gpu_copies", 2},
            {"changed_pixels", static_cast<qint64>(difference)},
            {"readback_scope", "Final probe assertion only; both transfer operations are GPU CopyResource."},
            {"scope", "Two devices in one test process; IPC/process isolation not yet tested."}};
}

QJsonObject inspectAlpha(const QImage& image) {
    int transparent = 0;
    int solid = 0;
    int partial = 0;
    int invalid = 0;
    for (int y = 0; y < image.height(); ++y) {
        const auto* pixels = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const auto pixel = pixels[x];
            const int alpha = qAlpha(pixel);
            transparent += alpha == 0;
            solid += alpha == 255;
            partial += alpha > 0 && alpha < 255;
            invalid += qRed(pixel) > alpha || qGreen(pixel) > alpha || qBlue(pixel) > alpha;
        }
    }
    require(transparent > image.width() * image.height() / 2, "Transparent background is missing");
    require(solid > image.width() * image.height() / 50, "Fixture geometry was not rendered");
    require(partial > 0, "4x MSAA did not produce coverage alpha");
    require(invalid == 0, "Output is not valid premultiplied BGRA");
    require(image.pixel(0, 0) == 0 && image.pixel(image.width() - 1, image.height() - 1) == 0,
            "Transparent corner contains residual RGB");
    for (int x = 0; x < image.width(); ++x) {
        require(image.pixel(x, 0) == 0 && image.pixel(x, image.height() - 1) == 0,
                "Fixture geometry is clipped at a horizontal output boundary");
    }
    for (int y = 0; y < image.height(); ++y) {
        require(image.pixel(0, y) == 0 && image.pixel(image.width() - 1, y) == 0,
                "Fixture geometry is clipped at a vertical output boundary");
    }
    return {{"transparent_pixels", transparent},
            {"opaque_pixels", solid},
            {"coverage_pixels", partial},
            {"invalid_premultiplied_pixels", invalid}};
}

void saveImage(const QDir& output, const QString& name, const QImage& image) {
    require(image.save(output.filePath(name), "PNG"), "Writing probe PNG failed");
}

void saveComposites(const QDir& output, const QImage& image) {
    for (const bool dark : {false, true}) {
        QImage composed(image.size(), QImage::Format_ARGB32);
        const int background = dark ? 24 : 246;
        for (int y = 0; y < image.height(); ++y) {
            const auto* source = reinterpret_cast<const QRgb*>(image.constScanLine(y));
            auto* target = reinterpret_cast<QRgb*>(composed.scanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                const auto pixel = source[x];
                const int remainder = (background * (255 - qAlpha(pixel)) + 127) / 255;
                target[x] = qRgb(qRed(pixel) + remainder, qGreen(pixel) + remainder, qBlue(pixel) + remainder);
            }
        }
        saveImage(output, dark ? "dark-background.png" : "light-background.png", composed);
    }
}

QJsonObject summarize(std::vector<double> samples) {
    require(!samples.empty(), "No timing samples");
    std::sort(samples.begin(), samples.end());
    return {{"minimum_ms", samples.front()},
            {"median_ms", samples[samples.size() / 2]},
            {"p95_ms", samples[static_cast<std::size_t>(std::ceil(samples.size() * 0.95)) - 1]},
            {"maximum_ms", samples.back()},
            {"samples", static_cast<int>(samples.size())}};
}

QJsonObject measure(Renderer& renderer) {
    auto makeQuery = [&](D3D11_QUERY kind) {
        const D3D11_QUERY_DESC description{kind, 0};
        ComPtr<ID3D11Query> query;
        require(SUCCEEDED(renderer.device()->CreateQuery(&description, &query)), "GPU query allocation failed");
        return query;
    };
    auto disjoint = makeQuery(D3D11_QUERY_TIMESTAMP_DISJOINT);
    auto begin = makeQuery(D3D11_QUERY_TIMESTAMP);
    auto end = makeQuery(D3D11_QUERY_TIMESTAMP);
    std::vector<double> cpu;
    std::vector<double> gpu;
    cpu.reserve(kTimingSamples);
    gpu.reserve(kTimingSamples);
    for (int sample = -4; sample < kTimingSamples; ++sample) {
        renderer.context()->Begin(disjoint.Get());
        renderer.context()->End(begin.Get());
        const auto started = Clock::now();
        renderer.render(0.3f + sample * 0.02f);
        const double submitted = elapsedMs(started);
        renderer.context()->End(end.Get());
        renderer.context()->End(disjoint.Get());
        renderer.context()->Flush();
        const auto frequency = waitQuery<D3D11_QUERY_DATA_TIMESTAMP_DISJOINT>(renderer.context(), disjoint.Get());
        const auto first = waitQuery<UINT64>(renderer.context(), begin.Get());
        const auto last = waitQuery<UINT64>(renderer.context(), end.Get());
        require(!frequency.Disjoint && frequency.Frequency > 0 && last >= first, "GPU timestamp sample is invalid");
        if (sample >= 0) {
            cpu.push_back(submitted);
            gpu.push_back(1000.0 * static_cast<double>(last - first) / static_cast<double>(frequency.Frequency));
        }
    }
    return {{"cpu_render_and_submit", summarize(std::move(cpu))},
            {"gpu_timestamp_interval", summarize(std::move(gpu))},
            {"notes",
             "Isolated device; debug layer when available; four warmup frames; no pixel readback in timing loop. "
             "GPU interval includes command scheduling gaps, not GPU utilization."}};
}

QJsonArray debugErrors(ID3D11Device& device) {
    QJsonArray errors;
    ComPtr<ID3D11InfoQueue> queue;
    if (FAILED(device.QueryInterface(IID_PPV_ARGS(&queue)))) {
        return errors;
    }
    const UINT64 messages = queue->GetNumStoredMessagesAllowedByRetrievalFilter();
    require(messages <= 256 && queue->GetNumMessagesDiscardedByMessageCountLimit() == 0,
            "D3D11 debug queue exceeded its sampling limit");
    for (UINT64 index = 0; index < messages; ++index) {
        SIZE_T size = 0;
        require(SUCCEEDED(queue->GetMessage(index, nullptr, &size)) && size <= 64 * 1024,
                "Invalid D3D11 debug message size");
        auto storage = std::make_unique<std::byte[]>(size);
        auto* message = reinterpret_cast<D3D11_MESSAGE*>(storage.get());
        require(SUCCEEDED(queue->GetMessage(index, message, &size)), "D3D11 debug message retrieval failed");
        if (message->Severity == D3D11_MESSAGE_SEVERITY_CORRUPTION ||
            message->Severity == D3D11_MESSAGE_SEVERITY_ERROR) {
            errors.append(QString::fromUtf8(message->pDescription));
        }
    }
    return errors;
}

QJsonObject runProbe(const QDir& output) {
    QJsonObject report{{"scope", "M0 isolated hardware fixture; not the public SDK or Desktop integration"},
                       {"engine", "DiligentCore 2.5.6"},
                       {"backend", "D3D11 hardware / FL11_0 / MSAA4"},
                       {"format", "BGRA8_UNORM, sRGB encoded color, coverage-premultiplied alpha"},
                       {"triangle_count", 36},
                       {"triangles_submitted_per_frame_including_shadow_pass", 72},
                       {"known_shadow_map_bytes", 1024 * 1024 * 4},
                       {"output_edge_pixels", static_cast<int>(kEdge)},
                       {"known_color_depth_output_bytes", static_cast<qint64>(kEdge) * kEdge * 36},
                       {"known_allocation_note",
                        "Texture payload estimate only; excludes driver/engine overhead; not measured VRAM."}};
    const auto before = privateBytes();
    const auto started = Clock::now();
    auto renderer = std::make_unique<Renderer>(kEdge);
    report.insert("device_and_fixture_initialization_ms", elapsedMs(started));
    const auto& adapter = renderer->adapter();
    report.insert("adapter", QJsonObject{{"name", QString::fromStdWString(adapter.name)},
                                         {"luid_low", static_cast<qint64>(adapter.luidLow)},
                                         {"luid_high", adapter.luidHigh},
                                         {"feature_level", static_cast<int>(adapter.featureLevel)},
                                         {"debug_layer", adapter.debugLayer},
                                         {"software_fallback", false}});
    report.insert("private_bytes_before_device", static_cast<qint64>(before));
    report.insert("private_bytes_after_initialization", static_cast<qint64>(privateBytes()));

    renderer->render(0.35f);
    const QImage normal = readback(*renderer);
    report.insert("alpha", inspectAlpha(normal));
    report.insert("shared_texture_interop", sharedTextureRoundTrip(*renderer, normal));
    saveImage(output, "geometry.png", normal);
    saveComposites(output, normal);
    renderer->render(0.35f, false, true, false);
    const QImage noShadow = readback(*renderer);
    const auto shadowChanged = differentPixels(normal, noShadow);
    saveImage(output, "shadow-disabled-control.png", noShadow);
    require(shadowChanged > 50, "Shadow disabled control did not change geometric shadowing");
    report.insert("shadows", QJsonObject{{"shadow_map_edge", 1024},
                                         {"disabled_changed_pixels", static_cast<qint64>(shadowChanged)},
                                         {"lighting_scope",
                                          "Fixture diffuse lighting and depth comparison shadow; not PBR/IBL."}});
    renderer->render(0.35f, true);
    const QImage reversed = readback(*renderer);
    const auto reordered = differentPixels(normal, reversed);
    require(reordered == 0, "Depth output changes when object draw order is reversed");
    renderer->render(0.35f, true, false);
    const QImage noDepth = readback(*renderer);
    const auto depthChanged = differentPixels(normal, noDepth);
    require(depthChanged > 1000, "Depth disabled control did not change occlusion");
    saveImage(output, "depth-disabled-control.png", noDepth);
    renderer->render(1.05f);
    const QImage rotated = readback(*renderer);
    const auto rotatedChanged = differentPixels(normal, rotated);
    require(rotatedChanged > 1000, "Model rotation did not change the geometric image");
    saveImage(output, "geometry-rotated.png", rotated);
    report.insert("depth_and_rotation",
                  QJsonObject{{"reordered_draw_changed_pixels", static_cast<qint64>(reordered)},
                              {"depth_disabled_changed_pixels", static_cast<qint64>(depthChanged)},
                              {"rotation_changed_pixels", static_cast<qint64>(rotatedChanged)}});
    report.insert("timings", measure(*renderer));
    report.insert("private_bytes_after_sampling", static_cast<qint64>(privateBytes()));
    const auto errors = debugErrors(*renderer->device());
    report.insert("d3d11_errors", errors);
    require(errors.isEmpty(), "D3D11 debug layer reported errors");
    require(renderer->device()->GetDeviceRemovedReason() == S_OK, "Device was removed during probe");
    renderer.reset();
    report.insert("private_bytes_after_device_release", static_cast<qint64>(privateBytes()));

    QJsonArray sizes;
    for (const std::uint32_t edge : {128U, 256U, 1024U}) {
        Renderer scaled(edge);
        scaled.render(0.35f);
        const auto image = readback(scaled);
        sizes.append(QJsonObject{{"edge_pixels", static_cast<int>(edge)}, {"alpha", inspectAlpha(image)}});
        require(debugErrors(*scaled.device()).isEmpty(), "D3D11 error during target size change fixture");
    }
    report.insert("physical_pixel_size_checks", sizes);
    report.insert("status", "passed");
    return report;
}

}  // namespace

int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);
    if (application.arguments().size() != 2) {
        std::fprintf(stderr, "Usage: cd_scene3d_probe <fixed-output-directory>\n");
        return 2;
    }
    const QDir output(application.arguments().at(1));
    if (!QDir().mkpath(output.absolutePath())) {
        std::fprintf(stderr, "Cannot create probe output directory\n");
        return 2;
    }
    QJsonObject report;
    int exitCode = 0;
    try {
        report = runProbe(output);
    } catch (const std::exception& error) {
        report = {{"status", "failed"}, {"error", QString::fromUtf8(error.what())}};
        std::fprintf(stderr, "%s\n", error.what());
        exitCode = 1;
    }
    QFile file(output.filePath("report.json"));
    const QByteArray json = QJsonDocument(report).toJson(QJsonDocument::Indented);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(json) != json.size()) {
        std::fprintf(stderr, "Cannot write probe report\n");
        return 2;
    }
    std::fwrite(json.constData(), 1, static_cast<std::size_t>(json.size()), stdout);
    return exitCode;
}
