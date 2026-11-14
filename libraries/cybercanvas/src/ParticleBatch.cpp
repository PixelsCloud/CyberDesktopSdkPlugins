#include "src/ParticleBatch.h"

#include <CyberCanvas/Canvas.h>
#include <CyberCanvas/Image.h>
#include <CyberCanvas/Native.h>
#include <CyberCanvas/Particles.h>
#include <CyberCanvas/Sprites.h>
#include <d2d1_3.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <memory>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace cybercanvas {
namespace {
constexpr uint32_t kMaximumParticles = 65536;
constexpr uint32_t kMaximumCirclePixels = 512;

uint32_t bucket(double pixels) {
    uint32_t result = 8;
    while (result < pixels && result < kMaximumCirclePixels) {
        result *= 2;
    }
    return result;
}

uint32_t cellAt(const ParticleView& particle, uint32_t cells) {
    return std::min(cells - 1, uint32_t(std::clamp(particle.age / particle.lifetime, 0., 1.) * cells));
}

void legacy(Canvas& canvas, const ParticleView& particle, const ImageData* atlas, uint32_t cells) {
    if (atlas) {
        canvas.saved([&] {
            canvas.translate(particle.position.x, particle.position.y);
            canvas.rotate(particle.rotation);
            canvas.image(*atlas, {-particle.size / 2, -particle.size / 2, particle.size, particle.size},
                         {.cell = cellAt(particle, cells),
                          .cells = cells,
                          .opacity = (particle.color & 255) / 255.,
                          .clip = false});
        });
    } else {
        canvas.oval(particle.position.x, particle.position.y, particle.size / 2, particle.size / 2, particle.color);
    }
}
}  // namespace

struct ParticleBatch::Impl {
    struct ImageAtlas {
        uint64_t id = 0, bytes = 0, age = 0;
        uint32_t cells = 0;
        SpriteAtlas texture;
        std::array<D2D1_RECT_U, 256> rectangles{};
    };

    SpriteAtlas circles;
    std::vector<std::unique_ptr<ImageAtlas>> images;
    uint64_t imageBytes = 0, imageClock = 0;
    uint32_t maximumBucket = 0;
    std::array<D2D1_RECT_U, 7> rectangles{};
    std::vector<D2D1_RECT_F> destinations;
    std::vector<D2D1_RECT_U> sources;
    std::vector<D2D1_MATRIX_3X2_F> poses;
    std::vector<D2D1_COLOR_F> colors;
    ComPtr<IUnknown> bufferLease;
    uint64_t atlasBytes = 0;

    void clear() {
        destinations.clear();
        sources.clear();
        poses.clear();
        colors.clear();
    }

    uint64_t scratchBytes() const {
        return destinations.capacity() * sizeof(D2D1_RECT_F) + sources.capacity() * sizeof(D2D1_RECT_U) +
               poses.capacity() * sizeof(D2D1_MATRIX_3X2_F) + colors.capacity() * sizeof(D2D1_COLOR_F);
    }

    void reserve(Canvas& canvas, size_t count) {
        if (count <= destinations.capacity()) {
            return;
        }
        const auto capacity = std::min(size_t(kMaximumParticles), std::max(count, destinations.capacity() * 2));
        constexpr size_t stride =
            sizeof(D2D1_RECT_F) + sizeof(D2D1_RECT_U) + sizeof(D2D1_MATRIX_3X2_F) + sizeof(D2D1_COLOR_F);
        const auto previousLease = bufferLease;
        auto lease = canvas.resourceAccount().acquire(capacity * stride);
        std::vector<D2D1_RECT_F> nextDestinations;
        std::vector<D2D1_RECT_U> nextSources;
        std::vector<D2D1_MATRIX_3X2_F> nextPoses;
        std::vector<D2D1_COLOR_F> nextColors;
        nextDestinations.reserve(capacity);
        nextSources.reserve(capacity);
        nextPoses.reserve(capacity);
        nextColors.reserve(capacity);
        destinations.swap(nextDestinations);
        sources.swap(nextSources);
        poses.swap(nextPoses);
        colors.swap(nextColors);
        bufferLease = std::move(lease);
    }

    bool prepareCircles(Canvas& canvas, uint32_t requested) {
        const auto maximum = std::max(maximumBucket, requested);
        uint32_t width = 0;
        size_t index = 0;
        for (uint32_t size = 8; size <= maximum; size *= 2) {
            rectangles[index++] = D2D1::RectU(width, 0, width + size + 2, size + 2);
            width += size + 2;
        }
        const bool changed = maximum != maximumBucket || !circles.bitmap();
        circles.prepare(canvas, {width, maximum + 2, 1}, maximum, [&](Canvas& layer) {
            uint32_t x = 0;
            for (uint32_t size = 8; size <= maximum; size *= 2) {
                layer.oval(x + 1 + size / 2., 1 + size / 2., size / 2., size / 2., 0xffffffff);
                x += size + 2;
            }
        });
        maximumBucket = maximum;
        atlasBytes = uint64_t(width) * (maximum + 2) * 4;
        return changed;
    }

    ImageAtlas* prepareImage(Canvas& canvas, const ImageData& source, uint32_t cells, ID2D1Bitmap* original,
                             uint64_t& builds) {
        for (auto& image : images) {
            if (image->id == source.id() && image->cells == cells) {
                image->age = ++imageClock;
                return image.get();
            }
        }
        const auto cellWidth = source.width() / cells;
        if (cellWidth > 4094 || source.height() > 4094) {
            return nullptr;
        }
        const auto columns = std::min(cells, 4096 / (cellWidth + 2));
        const auto rows = (cells + columns - 1) / columns;
        const auto width = columns * (cellWidth + 2), height = rows * (source.height() + 2);
        const auto bytes = uint64_t(width) * height * 4;
        constexpr uint64_t budget = 8 * 1024 * 1024;
        if (height > 4096 || bytes > budget) {
            return nullptr;
        }
        while (!images.empty() && (images.size() >= 8 || imageBytes + bytes > budget)) {
            const auto oldest = std::min_element(images.begin(), images.end(), [](const auto& a, const auto& b) {
                return a->age < b->age;
            });
            imageBytes -= (*oldest)->bytes;
            images.erase(oldest);
        }
        auto image = std::make_unique<ImageAtlas>();
        image->id = source.id();
        image->cells = cells;
        image->bytes = bytes;
        image->age = ++imageClock;
        image->texture.prepare(canvas, {width, height, 1}, source.id(), [&](Canvas& layer) {
            for (uint32_t cell = 0; cell < cells; ++cell) {
                const auto x = cell % columns * (cellWidth + 2), y = cell / columns * (source.height() + 2);
                image->rectangles[cell] = D2D1::RectU(x, y, x + cellWidth + 2, y + source.height() + 2);
                // Transparent texels give rotated sprites antialiased edges and
                // isolate neighboring animation frames under linear sampling.
                layer.target->DrawBitmap(
                    original,
                    D2D1::RectF(float(x + 1), float(y + 1), float(x + 1 + cellWidth), float(y + 1 + source.height())),
                    1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                    D2D1::RectF(float(cell * cellWidth), 0, float((cell + 1) * cellWidth), float(source.height())));
            }
        });
        ++builds;
        imageBytes += bytes;
        images.push_back(std::move(image));
        return images.back().get();
    }

    void flush(Canvas& canvas, ID2D1Bitmap* atlas) {
        if (!destinations.empty() && !canvas.trySprites(atlas, destinations, sources, poses, colors)) {
            throw std::logic_error("Particle batch target changed during drawing");
        }
        clear();
    }
};

ParticleBatch::ParticleBatch() : impl_(std::make_unique<Impl>()) {}

ParticleBatch::~ParticleBatch() = default;

ParticleBatchStats ParticleBatch::draw(Canvas& canvas, std::span<const ParticleView> particles, const ImageData* atlas,
                                       uint32_t cells) {
    if (particles.size() > kMaximumParticles || !cells || cells > 256 ||
        (atlas && (atlas->width() % cells || !atlas->height()))) {
        throw std::invalid_argument("Invalid particle batch size or atlas");
    }
    for (const auto& particle : particles) {
        if (!std::isfinite(particle.position.x) || !std::isfinite(particle.position.y) ||
            std::abs(particle.position.x) > 1e7 || std::abs(particle.position.y) > 1e7 ||
            !std::isfinite(particle.size) || particle.size < 0 || particle.size > 1024 ||
            !std::isfinite(particle.rotation) || std::abs(particle.rotation) > 36000 ||
            (atlas && (!std::isfinite(particle.age) || !std::isfinite(particle.lifetime) || particle.lifetime <= 0))) {
            throw std::invalid_argument("Invalid particle draw state");
        }
    }
    auto& self = *impl_;
    self.clear();
    ParticleBatchStats stats;
    if (particles.empty()) {
        // Retire materials immediately; bounded arrays stay warm until Canvas idle trim.
        self.circles.reset();
        self.images.clear();
        self.imageBytes = 0;
        self.maximumBucket = 0;
        self.atlasBytes = 0;
        stats.scratchBytes = self.scratchBytes();
        return stats;
    }
    ComPtr<ID2D1DeviceContext3> context;
    const bool batched = SUCCEEDED(canvas.target.As(&context));
    D2D1_MATRIX_3X2_F transform;
    canvas.target->GetTransform(&transform);
    float dpiX = 0, dpiY = 0;
    canvas.target->GetDpi(&dpiX, &dpiY);
    const auto bounds = canvas.target->GetSize();
    const double a = transform._11 * dpiX / 96., b = transform._12 * dpiY / 96.;
    const double c = transform._21 * dpiX / 96., d = transform._22 * dpiY / 96.;
    const double trace = a * a + b * b + c * c + d * d, determinant = a * d - b * c;
    const double scale =
        std::sqrt((trace + std::sqrt(std::max(0., trace * trace - 4 * determinant * determinant))) / 2);
    const auto visible = [&](const ParticleView& particle) {
        if (particle.size <= 0 || !(particle.color & 255)) {
            return false;
        }
        const auto center = D2D1::Matrix3x2F::ReinterpretBaseType(&transform)
                                ->TransformPoint(D2D1::Point2F(float(particle.position.x), float(particle.position.y)));
        const double radius = particle.size * (atlas ? .707107 : .5);
        const double rx = radius * (std::abs(transform._11) + std::abs(transform._21)) + 192. / dpiX;
        const double ry = radius * (std::abs(transform._12) + std::abs(transform._22)) + 192. / dpiY;
        return center.x + rx >= 0 && center.y + ry >= 0 && center.x - rx <= bounds.width &&
               center.y - ry <= bounds.height;
    };
    uint32_t largest = 0;
    for (const auto& particle : particles) {
        if (!visible(particle)) {
            ++stats.culled;
        } else if (!atlas && particle.size * scale <= kMaximumCirclePixels) {
            largest = std::max(largest, bucket(particle.size * scale));
        }
    }
    if (stats.culled == particles.size()) {
        stats.atlasBytes = self.atlasBytes + self.imageBytes;
        stats.scratchBytes = self.scratchBytes();
        return stats;
    }
    SurfaceImage bitmap;
    Impl::ImageAtlas* image = nullptr;
    if (batched && atlas) {
        bitmap = canvas.imageBitmap(*atlas);
        image = self.prepareImage(canvas, *atlas, cells, bitmap.Get(), stats.atlasBuilds);
        if (image) {
            bitmap = image->texture.bitmap();
        }
    } else if (batched && largest) {
        stats.atlasBuilds = self.prepareCircles(canvas, largest);
        bitmap = self.circles.bitmap();
    }
    if (batched) {
        self.reserve(canvas, particles.size() - stats.culled);
    }
    for (const auto& particle : particles) {
        if (!visible(particle)) {
            continue;
        }
        const bool oversizedImage =
            atlas && particle.size * scale / std::max(atlas->width() / cells, atlas->height()) > 4;
        if (!batched || (atlas && (!image || oversizedImage)) ||
            (!atlas && particle.size * scale > kMaximumCirclePixels)) {
            if (batched) {
                self.flush(canvas, bitmap.Get());
            }
            legacy(canvas, particle, atlas, cells);
            ++stats.fallbacks;
            continue;
        }
        double width = particle.size, height = particle.size;
        D2D1_RECT_U source;
        D2D1_COLOR_F tint = D2D1::ColorF(1, 1, 1, float((particle.color & 255) / 255.));
        auto pose = D2D1::Matrix3x2F::Identity();
        if (atlas) {
            const auto cellWidth = atlas->width() / cells, cell = cellAt(particle, cells);
            const double fit = particle.size / std::max(cellWidth, atlas->height());
            width = (cellWidth + 2) * fit;
            height = (atlas->height() + 2) * fit;
            source = image->rectangles[cell];
            pose = D2D1::Matrix3x2F::Rotation(float(particle.rotation),
                                              D2D1::Point2F(float(particle.position.x), float(particle.position.y)));
        } else {
            const auto diameter = bucket(particle.size * scale);
            const auto index = size_t(std::countr_zero(diameter) - 3);
            source = self.rectangles[index];
            width = height = particle.size * (diameter + 2) / diameter;
            tint = color(particle.color);
        }
        self.destinations.push_back(
            D2D1::RectF(float(particle.position.x - width / 2), float(particle.position.y - height / 2),
                        float(particle.position.x + width / 2), float(particle.position.y + height / 2)));
        self.sources.push_back(source);
        self.poses.push_back(pose);
        self.colors.push_back(tint);
    }
    if (batched) {
        self.flush(canvas, bitmap.Get());
    }
    stats.atlasBytes = self.atlasBytes + self.imageBytes;
    stats.scratchBytes = self.scratchBytes();
    return stats;
}
}  // namespace cybercanvas
