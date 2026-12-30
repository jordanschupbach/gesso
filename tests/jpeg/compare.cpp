// Compares how gesso reads JPEG files with libjpeg: files that are given, and random ones of every
// kind. Then it damages them, which must do no harm. Usage: compare-jpeg FILE...
// With --make FILE KIND, it writes one of the files that tests/jpeg.cpp has.
#include "gesso.h"
#include "file.h"
#include <algorithm>
#include <csetjmp>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <random>
#include <stdexcept>
#include <jpeglib.h>

using namespace gesso;
using Bytes = std::vector<std::uint8_t>;

struct Errors : jpeg_error_mgr {
    std::jmp_buf back;
    Errors() {
        jpeg_std_error(this);
        error_exit = [](j_common_ptr c) { std::longjmp(static_cast<Errors *>(c->err)->back, 1); };
        output_message = [](j_common_ptr) {};
    }
};

// The image as libjpeg reads it, or nothing if that fails or it complains.
static std::optional<Image> theirs(const Bytes &file) {
    static Bytes rows;
    static jpeg_decompress_struct in;
    Errors errors;
    in.err = &errors;
    if (setjmp(errors.back)) {
        jpeg_destroy_decompress(&in);
        return {};
    }
    jpeg_create_decompress(&in);
    jpeg_mem_src(&in, file.data(), static_cast<unsigned long>(file.size()));
    jpeg_read_header(&in, TRUE);
    in.out_color_space = in.num_components == 4 ? JCS_CMYK : JCS_RGB;
    jpeg_start_decompress(&in);
    const std::size_t row = in.output_width * static_cast<std::size_t>(in.output_components);
    rows.resize(row * in.output_height);
    while (in.output_scanline < in.output_height) {
        std::uint8_t *to = rows.data() + in.output_scanline * row;
        jpeg_read_scanlines(&in, &to, 1);
    }
    jpeg_finish_decompress(&in);
    const bool complains = errors.num_warnings, adobe = in.saw_Adobe_marker, four = in.num_components == 4;
    Image image(static_cast<int>(in.output_width), static_cast<int>(in.output_height));
    jpeg_destroy_decompress(&in);
    if (complains) return {};
    for (std::size_t i = 0; i < image.pixels.size(); i++) {
        unsigned c[4] = {};
        for (std::size_t k = 0; k < (four ? 4u : 3u); k++) c[k] = four && !adobe ? 255u - rows[i * 4 + k] : rows[i * (four ? 4 : 3) + k];
        if (four) for (std::size_t k = 0; k < 3; k++) c[k] = (c[k] * c[3] + 127) / 255; // libjpeg leaves that to others
        image.pixels[i] = c[0] | c[1] << 8 | c[2] << 16 | 0xff000000;
    }
    return image;
}

struct Counts {
    int files = 0, compared = 0, wrong = 0;
};

static void compare(const Bytes &file, const std::string &name, Counts &counts) {
    std::optional<Image> want = theirs(file), got;
    std::string problem;
    try {
        got = Image::decode(file);
    } catch (const std::runtime_error &e) {
        problem = e.what();
    }
    counts.files++;
    if (!want) return; // gesso may be more or less strict
    if (problem.ends_with("not supported")) return void(std::printf("%s: %s\n", name.c_str(), problem.c_str()));
    counts.compared++;
    if (got && want->width == got->width && want->pixels == got->pixels) return;
    counts.wrong++;
    int most = 0;
    if (got) for (std::size_t i = 0; i < got->pixels.size() && i < want->pixels.size(); i++)
        for (int shift : {0, 8, 16}) most = std::max(most, std::abs(static_cast<int>(got->pixels[i] >> shift & 255) - static_cast<int>(want->pixels[i] >> shift & 255)));
    std::printf("%s: %s, but libjpeg reads it; largest difference %d\n", name.c_str(), got ? "gesso sees something else" : problem.c_str(), most);
}

struct Kind {
    J_COLOR_SPACE from = JCS_RGB, to = JCS_YCbCr;
    int width = 0, height = 0, quality = 75, across[4] = {1, 1, 1, 1}, down[4] = {1, 1, 1, 1};
    bool progressive = false, own_scans = false, optimize = false, adobe = true;
    unsigned restart = 0;
};

static Bytes encode(const Kind &kind, const Bytes &pixels, int channels) {
    jpeg_compress_struct out;
    Errors errors;
    out.err = &errors;
    unsigned char *data = nullptr;
    unsigned long size = 0;
    if (setjmp(errors.back)) {
        jpeg_destroy_compress(&out);
        std::free(data);
        return {};
    }
    jpeg_create_compress(&out);
    jpeg_mem_dest(&out, &data, &size);
    out.image_width = static_cast<JDIMENSION>(kind.width), out.image_height = static_cast<JDIMENSION>(kind.height);
    out.input_components = channels;
    out.in_color_space = kind.from;
    jpeg_set_defaults(&out);
    jpeg_set_colorspace(&out, kind.to);
    jpeg_set_quality(&out, kind.quality, FALSE);
    for (int i = 0; i < out.num_components; i++) out.comp_info[i].h_samp_factor = kind.across[i], out.comp_info[i].v_samp_factor = kind.down[i];
    if (kind.progressive) jpeg_simple_progression(&out);
    static jpeg_scan_info scans[4];
    if (kind.own_scans && !kind.progressive) { // each color by itself
        for (int i = 0; i < out.num_components; i++) scans[i] = {1, {i, 0, 0, 0}, 0, 63, 0, 0};
        out.scan_info = scans, out.num_scans = out.num_components;
    }
    out.optimize_coding = kind.optimize;
    out.restart_interval = kind.restart;
    if (!kind.adobe) out.write_Adobe_marker = FALSE;
    jpeg_start_compress(&out, TRUE);
    while (out.next_scanline < out.image_height) {
        auto *row = const_cast<std::uint8_t *>(pixels.data()) + out.next_scanline * static_cast<std::size_t>(kind.width) * static_cast<std::size_t>(channels);
        jpeg_write_scanlines(&out, &row, 1);
    }
    jpeg_finish_compress(&out);
    jpeg_destroy_compress(&out);
    Bytes file(data, data + size);
    std::free(data);
    return file;
}

static Bytes random_file(std::mt19937 &random) {
    Kind kind;
    constexpr struct { J_COLOR_SPACE from, to; int channels; } spaces[] = {
        {JCS_GRAYSCALE, JCS_GRAYSCALE, 1}, {JCS_RGB, JCS_YCbCr, 3}, {JCS_RGB, JCS_YCbCr, 3}, {JCS_RGB, JCS_RGB, 3}, {JCS_CMYK, JCS_CMYK, 4}, {JCS_CMYK, JCS_YCCK, 4}};
    const auto space = spaces[random() % 6];
    kind.from = space.from, kind.to = space.to;
    kind.width = 1 + static_cast<int>(random() % (random() % 4 ? 40 : 300)), kind.height = 1 + static_cast<int>(random() % (random() % 4 ? 40 : 200));
    kind.quality = 1 + static_cast<int>(random() % 100);
    for (int i = 0; i < space.channels; i++) {
        const int most = random() % 8 ? 2 : 4;
        kind.across[i] = 1 + static_cast<int>(random()) % most * (random() % 2), kind.down[i] = 1 + static_cast<int>(random() % 2) * (random() % 2 ? 1 : 0);
        kind.across[i] = std::clamp(kind.across[i], 1, 4);
        if (i && random() % 2) kind.across[i] = kind.down[i] = 1; // as usual
    }
    kind.progressive = random() % 2, kind.own_scans = random() % 3 == 0, kind.optimize = random() % 2;
    kind.adobe = kind.to != JCS_CMYK || random() % 2;
    if (random() % 3 == 0) kind.restart = 1 + static_cast<unsigned>(random() % 12);
    Bytes pixels(static_cast<std::size_t>(kind.width * kind.height * space.channels));
    const int smooth = static_cast<int>(random() % 3); // noise, few values, or slow changes
    const std::size_t row = static_cast<std::size_t>(kind.width * space.channels);
    for (std::size_t i = 0; i < pixels.size(); i++)
        pixels[i] = static_cast<std::uint8_t>(smooth == 0 ? random() : smooth == 1 ? random() % 3 * 255 / 2 : (i % row) / 3 + i / row * 2);
    return encode(kind, pixels, space.channels);
}

// Four colors, for tests/jpeg.cpp
static int make(const char *file, const std::string &which) {
    Kind kind;
    kind.width = 40, kind.height = 24, kind.quality = 90, kind.optimize = true;
    kind.across[0] = kind.down[0] = 2;
    kind.progressive = which == "progressive";
    if (which == "usual") kind.restart = 2;
    Bytes pixels;
    for (int y = 0; y < kind.height; y++)
        for (int x = 0; x < kind.width; x++) {
            const std::uint32_t c = y < 8 ? x < 16 ? 0xff0000 : 0x00ff00 : x < 16 ? 0x0000ff : 0xffcc33;
            for (int shift : {16, 8, 0}) pixels.push_back(static_cast<std::uint8_t>(c >> shift));
        }
    const Bytes data = encode(kind, pixels, 3);
    std::FILE *f = std::fopen(file, "wb");
    std::fwrite(data.data(), 1, data.size(), f);
    return std::fclose(f);
}

int main(int argc, char **argv) {
    if (argc == 4 && !std::strcmp(argv[1], "--make")) return make(argv[2], argv[3]);
    Counts given, made;
    for (int i = 1; i < argc; i++) compare(read_file(argv[i]), argv[i], given);
    std::mt19937 random(1);
    int read = 0;
    constexpr int count = 6000;
    for (int i = 0; i < count; i++) {
        Bytes file = random_file(random);
        if (file.empty()) continue; // a kind that libjpeg cannot write
        compare(file, "random file " + std::to_string(i), made);
        for (std::size_t n = 1 + random() % 4; n--;) file[random() % file.size()] = static_cast<std::uint8_t>(random() % 3 ? random() : 255);
        if (random() % 4 == 0) file.resize(random() % file.size());
        try {
            read += Image::decode(file).width > 0;
        } catch (const std::runtime_error &) {
        }
    }
    std::printf("%d files, %d compared, %d differ; %d random ones, %d compared, %d differ; of those, damaged, %d were read\n", given.files,
                given.compared, given.wrong, made.files, made.compared, made.wrong, read);
    return given.wrong || made.wrong || made.compared < 4000;
}
