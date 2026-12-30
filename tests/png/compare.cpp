// Compares how gesso reads PNG files with libpng: files that are given, and random ones of
// every kind. Usage: compare-png FILE...
#include "gesso.h"
#include "file.h"
#include "pixels.h"
#include <algorithm>
#include <cstdio>
#include <optional>
#include <png.h>
#include <random>
#include <stdexcept>

using namespace gesso;
using Bytes = std::vector<std::uint8_t>;

// The image as libpng reads it, or nothing if that fails.
static std::optional<Image> theirs(const Bytes &file) {
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, [](png_structp p, png_const_charp) { longjmp(png_jmpbuf(p), 1); }, [](png_structp, png_const_charp) {});
    png_infop info = png_create_info_struct(png);
    static Bytes pixels;
    static std::vector<std::uint8_t *> rows;
    static std::size_t width, height;
    struct Input { const Bytes &file; std::size_t at; } input = {file, 0};
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_read_struct(&png, &info, nullptr);
        return {};
    }
    png_set_read_fn(png, &input, [](png_structp p, png_bytep to, std::size_t n) {
        auto *in = static_cast<Input *>(png_get_io_ptr(p));
        if (n > in->file.size() - in->at) png_error(p, "the file ends");
        std::copy_n(in->file.data() + in->at, n, to);
        in->at += n;
    });
    png_read_info(png, info);
    png_set_scale_16(png);
    png_set_expand(png);
    png_set_gray_to_rgb(png);
    png_set_add_alpha(png, 255, PNG_FILLER_AFTER);
    png_set_interlace_handling(png);
    png_read_update_info(png, info);
    width = png_get_image_width(png, info), height = png_get_image_height(png, info);
    pixels.assign(width * height * 4, 0);
    rows.clear();
    for (std::size_t y = 0; y < height; y++) rows.push_back(pixels.data() + y * width * 4);
    png_read_image(png, rows.data());
    png_destroy_read_struct(&png, &info, nullptr);
    Image image(static_cast<int>(width), static_cast<int>(height));
    for (std::size_t i = 0; i < image.pixels.size(); i++) {
        const std::uint8_t *p = &pixels[4 * i];
        image.pixels[i] = scale(p[0] | std::uint32_t{p[1]} << 8 | std::uint32_t{p[2]} << 16 | 0xff000000, p[3]);
    }
    return image;
}

static bool same(const Bytes &file, const std::string &name) {
    std::optional<Image> want = theirs(file), got;
    std::string problem;
    try {
        got = Image::decode(file);
    } catch (const std::runtime_error &e) {
        problem = e.what();
    }
    if (want.has_value() == got.has_value() && (!want || (want->width == got->width && want->pixels == got->pixels))) return true;
    std::printf("%s: %s, but libpng %s\n", name.c_str(), got ? "gesso reads it" : problem.c_str(), want ? got ? "sees something else" : "reads it" : "does not");
    return false;
}

static Bytes random_file(std::mt19937 &random) {
    Bytes file;
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, [](png_structp, png_const_charp) {});
    png_infop info = png_create_info_struct(png);
    png_set_write_fn(png, &file, [](png_structp p, png_bytep from, std::size_t n) {
        auto *to = static_cast<Bytes *>(png_get_io_ptr(p));
        to->insert(to->end(), from, from + n);
    }, nullptr);
    constexpr int kinds[] = {PNG_COLOR_TYPE_GRAY, PNG_COLOR_TYPE_RGB, PNG_COLOR_TYPE_PALETTE, PNG_COLOR_TYPE_GRAY_ALPHA, PNG_COLOR_TYPE_RGBA};
    int kind = kinds[random() % 5], bits = 1 << (kind == PNG_COLOR_TYPE_GRAY ? random() % 5 : kind == PNG_COLOR_TYPE_PALETTE ? random() % 4 : 3 + random() % 2);
    unsigned width = 1 + static_cast<unsigned>(random() % (random() % 4 ? 20 : 700)), height = 1 + static_cast<unsigned>(random() % (random() % 4 ? 20 : 200));
    png_set_IHDR(png, info, width, height, bits, kind, random() % 2 ? PNG_INTERLACE_ADAM7 : PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_color palette[256];
    png_byte alpha[256];
    for (int i = 0; i < 256; i++) palette[i] = {static_cast<png_byte>(random()), static_cast<png_byte>(random()), static_cast<png_byte>(random())}, alpha[i] = static_cast<png_byte>(random());
    unsigned top = (1u << bits) - 1;
    if (kind == PNG_COLOR_TYPE_PALETTE) png_set_PLTE(png, info, palette, 1 << bits);
    if (random() % 2) {
        auto some = [&] { return static_cast<png_uint_16>(random() % 3 * top / 2); };
        png_color_16 clear = {0, some(), some(), some(), some()};
        if (kind == PNG_COLOR_TYPE_PALETTE) png_set_tRNS(png, info, alpha, 1 + static_cast<int>(random() % (1u << bits)), nullptr);
        else if (!(kind & PNG_COLOR_MASK_ALPHA)) png_set_tRNS(png, info, nullptr, 0, &clear);
    }
    png_set_compression_level(png, static_cast<int>(random() % 10));
    png_set_compression_strategy(png, static_cast<int>(random() % 5)); // some always use the fixed codes, or only them
    png_set_compression_buffer_size(png, 100 + random() % 10000);      // the size of each IDAT chunk
    png_set_filter(png, 0, random() % 2 ? PNG_ALL_FILTERS : 8 << random() % 5);
    png_write_info(png, info);
    std::size_t size = png_get_rowbytes(png, info);
    Bytes data(size * height);
    std::vector<std::uint8_t *> rows;
    int smooth = static_cast<int>(random() % 3); // noise, few values, or slow changes
    for (std::size_t i = 0; i < data.size(); i++)
        data[i] = static_cast<std::uint8_t>(smooth == 0 ? random() : smooth == 1 ? random() % 3 * 255 / 2 : i / 7 + i / size * 3);
    for (std::size_t y = 0; y < height; y++) rows.push_back(&data[y * size]);
    png_write_image(png, rows.data());
    png_write_end(png, nullptr);
    png_destroy_write_struct(&png, &info);
    return file;
}

int main(int argc, char **argv) {
    int wrong = 0, files = 0, read = 0;
    for (int i = 1; i < argc; i++, files++) {
        Bytes file = read_file(argv[i]);
        read += theirs(file).has_value();
        // Only the checksum of all pixels is wrong there. gesso leaves that out, since each chunk
        // has one too.
        if (std::string(argv[i]).ends_with("/badadler.png")) continue;
        wrong += !same(file, argv[i]);
    }
    std::mt19937 random(1);
    for (int i = 0; i < 3000; i++) wrong += !same(random_file(random), "random file " + std::to_string(i));
    std::printf("%d files, of which libpng reads %d, and 3000 random ones: %d differ\n", files, read, wrong);
    return wrong ? 1 : 0;
}
