#include "gesso.h"
#include "inflate.h"
#include "pixels.h"
#include "test.h"
#include <algorithm>
#include <random>
#include <stdexcept>

using namespace gesso;

TEST(pixels_have_the_alpha_multiplied_in) {
    CHECK_EQ(to_pixel(rgb(0x336699)), 0xff996633u);
    CHECK_EQ(to_pixel({1, 0.5f, 0, 0.5f}), 0x80004080u);
    CHECK_EQ(to_pixel({2, -1, 0, 1}), 0xff0000ffu);
}

// Checked with other programs that read PNG: a red pixel and a half transparent green one.
TEST(png_bytes) {
    Image image(2, 1, rgb(0xff0000));
    image.pixels[1] = to_pixel(rgb(0x00ff00, 0.5f));
    std::vector<std::uint8_t> png = image.encode_png();
    const std::uint8_t want[] = {
        0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n',
        0, 0, 0, 13, 'I', 'H', 'D', 'R', 0, 0, 0, 2, 0, 0, 0, 1, 8, 6, 0, 0, 0, 0xf4, 0x22, 0x7f, 0x8a,
        0, 0, 0, 20, 'I', 'D', 'A', 'T', 0x78, 0x01, 1, 9, 0, 0xf6, 0xff,
        0, 0xff, 0, 0, 0xff, 0, 0xff, 0, 0x80};
    CHECK(png.size() > sizeof want);
    CHECK(std::equal(want, want + sizeof want, png.begin()));
}

TEST(png_with_many_blocks) {
    Image image(300, 200, rgb(0x123456));
    // 200 rows of 1201 bytes make 4 blocks
    CHECK_EQ(image.encode_png().size(), 8u + 25 + 12 + 2 + 200 * 1201 + 4 * 5 + 4 + 12);
}

TEST(save_png_reports_errors) { CHECK(!Image(1, 1).save_png("/no/such/directory/a.png")); }

TEST(clear_sets_every_pixel) {
    for (int width : {1, 7, 16, 17, 100}) {
        Image image(width, 3);
        image.clear(rgb(0x336699));
        CHECK(image.pixels == std::vector<std::uint32_t>(static_cast<std::size_t>(width) * 3, 0xff996633u));
    }
    Image(0, 0).clear(rgb(0));
}

TEST(copy_swapped_exchanges_red_and_blue) {
    const std::uint32_t from[] = {0x44332211, 0xff0080fe, 0x01020304};
    for (int n = 0; n <= 3; n++) {
        std::uint32_t to[4] = {7, 7, 7, 7};
        const std::uint32_t want[] = {0x44112233, 0xfffe8000, 0x01040302};
        copy_swapped(to, from, n);
        for (int i = 0; i < 4; i++) CHECK_EQ(to[i], i < n ? want[i] : 7u);
    }
}

// "make test-png" compares with libpng; these are the parts that it cannot see.
TEST(png_files_come_back_as_they_were) {
    Image image(256, 256);
    for (std::uint32_t a = 0; a < 256; a++)
        for (std::uint32_t v = 0; v < 256; v++) image.pixels[a * 256 + v] = scale(v | (255 - v) << 8 | 0xff770000, a);
    CHECK(Image::decode(image.encode_png()).pixels == image.pixels);
    Image one(1, 1, rgb(0x123456));
    CHECK(Image::decode(one.encode_png()).pixels == one.pixels);
}

TEST(damaged_png_files_are_refused) {
    auto refused = [](const std::vector<std::uint8_t> &file) {
        try {
            Image::decode(file);
            return false;
        } catch (const std::runtime_error &) {
            return true;
        }
    };
    const std::vector<std::uint8_t> good = Image(5, 4, rgb(0x336699)).encode_png();
    CHECK(!refused(good));
    int accepted = 0;
    for (std::size_t i = 0; i < good.size() - 12; i++) { // the last chunk only says that it is the last
        std::vector<std::uint8_t> bad = good;
        accepted += !refused({good.begin(), good.begin() + static_cast<std::ptrdiff_t>(i)});
        bad[i] ^= 1;
        accepted += !refused(bad);
    }
    CHECK_EQ(accepted, 0);
    std::string problem;
    try {
        Image::load("/no/such/file.png");
    } catch (const std::runtime_error &e) {
        problem = e.what();
    }
    CHECK_EQ(problem, "cannot read /no/such/file.png");
}

// With the sanitizers of "make test-gcc", this finds reads and writes outside the data.
TEST(damaged_compressed_data_does_no_harm) {
    // "make test-png" has every kind of block; this one has codes of its own.
    const std::vector<std::uint8_t> good = {0x1d, 0xc6, 0x49, 0x01, 0x00, 0x00, 0x10, 0x40, 0xc0, 0xac, 0xa3, 0x7f, 0x88, 0x3d, 0x3c, 0x20,
                                            0x2a, 0x97, 0x9d, 0x37, 0x5e, 0x1d, 0x0c};
    const std::string text = "abaabbbabaababbaababaaaabaaabbbbbaa";
    CHECK(inflate(good.data(), good.size(), text.size()) == std::vector<std::uint8_t>(text.begin(), text.end()));
    std::vector<std::uint8_t> stored = {1, 2, 0, 0xfd, 0xff, 'a', 'b'}; // its size, and the same with all bits turned
    CHECK(inflate(stored.data(), stored.size(), 2) == std::vector<std::uint8_t>({'a', 'b'}));
    stored[3] = 0xfc;
    bool noticed = false;
    try {
        inflate(stored.data(), stored.size(), 2);
    } catch (const std::runtime_error &) {
        noticed = true;
    }
    CHECK(noticed);
    std::mt19937 random(1);
    int refused = 0;
    for (int i = 0; i < 20000; i++) {
        std::vector<std::uint8_t> bad = good;
        if (i % 3 == 0) for (std::uint8_t &b : bad) b = static_cast<std::uint8_t>(random());
        else for (int k = 0; k < 1 + i % 4; k++) bad[random() % bad.size()] = static_cast<std::uint8_t>(random());
        bad.resize(random() % (bad.size() + 1));
        try {
            inflate(bad.data(), bad.size(), 1 + random() % 1000);
        } catch (const std::runtime_error &) {
            refused++;
        }
    }
    CHECK(refused > 10000);
}
