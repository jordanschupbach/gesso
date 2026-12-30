// gesso: a 2D rendering engine. This file is the whole public interface.
//
//     gesso::Scene scene;
//     scene.fill(gesso::Path().circle({200, 150}, 100), gesso::rgb(0xd1495b));
//     gesso::Image image(400, 300, gesso::rgb(0xffffff));
//     gesso::cpu_renderer()->render(scene, image);
//     image.save_png("circle.png");
//
// x points right and y down, in pixels; the pixel at the top left covers (0, 0)
// to (1, 1). Angles are in radians, from x towards y: clockwise on the screen.
#pragma once
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace gesso {

struct Vec2 {
    float x = 0, y = 0;
    bool operator==(const Vec2 &) const = default;
};
constexpr Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
constexpr Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
constexpr Vec2 operator-(Vec2 a) { return {-a.x, -a.y}; }
constexpr Vec2 operator*(Vec2 a, float s) { return {a.x * s, a.y * s}; }
constexpr float dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
constexpr float cross(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }

// Maps (x, y) to (a x + c y + e, b x + d y + f), with the letters of SVG.
struct Affine {
    float a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    static Affine translate(Vec2 by) { return {1, 0, 0, 1, by.x, by.y}; }
    static Affine scale(float x, float y) { return {x, 0, 0, y, 0, 0}; }
    static Affine scale(float s) { return scale(s, s); }
    static Affine rotate(float angle);
    float determinant() const { return a * d - b * c; }
    Affine inverse() const; // the determinant must not be 0
};
constexpr Vec2 operator*(const Affine &m, Vec2 p) {
    return {m.a * p.x + m.c * p.y + m.e, m.b * p.x + m.d * p.y + m.f};
}
// The map that applies n first, then m.
Affine operator*(const Affine &m, const Affine &n);

// sRGB with alpha, each from 0 to 1; the alpha is not multiplied in.
struct Color {
    float r = 0, g = 0, b = 0, a = 1;
};
// rgb(0xff8000), rgb(0xff8000, 0.5f)
constexpr Color rgb(std::uint32_t hex, float alpha = 1) {
    return {static_cast<float>(hex >> 16 & 255) / 255, static_cast<float>(hex >> 8 & 255) / 255,
            static_cast<float>(hex & 255) / 255, alpha};
}

// Gradients are in the coordinates of the path they fill, before its transform.
// The stops go from 0 to 1 in ascending order; the end colors continue outside.
struct Stop {
    float at;
    Color color;
};
struct LinearGradient {
    Vec2 from, to;
    std::vector<Stop> stops;
};
struct RadialGradient {
    Vec2 center;
    float radius;
    std::vector<Stop> stops;
};

struct Image; // see below

// An image to draw. Copies share the pixels, which do not change:
//
//     gesso::Picture photo = gesso::Picture::load("photo.png");
//     scene.picture(photo, {20, 20}, photo.size());
class Picture {
public:
    // Reads a PNG or JPEG file, as Image::load does.
    static Picture load(const std::string &file);
    explicit Picture(Image image); // each side may have up to 65535 pixels, or it throws std::runtime_error

    const Image &image() const { return level(0); }
    Vec2 size() const;
    bool opaque() const; // whether no pixel is transparent
    // The image with its sides halved that many times, down to a single pixel, for drawing it
    // smaller than it is. They are made when the first of them is needed.
    const Image &level(int halved) const;
    int levels() const;
    bool operator==(const Picture &) const = default; // whether it is a copy
    std::uint64_t id() const;                         // a number that only copies share

private:
    struct Data;
    std::shared_ptr<const Data> data_;
};
// Fills a shape with a picture that covers this place, in the coordinates of the path. Outside,
// the pixels at its sides continue. A negative size mirrors it.
struct PicturePaint {
    Picture picture;
    Vec2 corner, size;
    float alpha = 1;
};
using Paint = std::variant<Color, LinearGradient, RadialGradient, PicturePaint>;

// A shape made of contours. Each function returns the path, so calls can be chained.
class Path {
public:
    enum class Verb : std::uint8_t { move, line, quad, cubic, close };

    Path &move_to(Vec2 p); // starts a contour
    Path &line_to(Vec2 p);
    Path &quad_to(Vec2 control, Vec2 p);
    Path &cubic_to(Vec2 control1, Vec2 control2, Vec2 p);
    Path &close();
    // Part of a circle, joined with a line to the contour drawn so far, if there is one.
    Path &arc(Vec2 center, float radius, float from, float to);

    // Whole contours.
    Path &rect(Vec2 corner, Vec2 size);
    Path &rounded_rect(Vec2 corner, Vec2 size, float radius);
    Path &circle(Vec2 center, float radius);

    const std::vector<Verb> &verbs() const { return verbs_; }
    const std::vector<Vec2> &points() const { return points_; } // 1, 1, 2, 3 or 0 for each verb

private:
    void start_if_needed(Vec2 p);
    std::vector<Verb> verbs_;
    std::vector<Vec2> points_;
};

struct FontStyle {
    bool bold = false, italic = false;
    int weight = 0; // instead of bold, from 1 to 1000: 300 is light, 400 normal, 600 between normal and bold
};

// What can be chosen in a variable font, by names such as "wght" for the weight, "wdth" for the
// width in percent, "slnt" for the angle and "opsz" for the size that it is made for.
struct FontAxis {
    std::string name;
    float least, usual, most, now;
};
struct AxisValue {
    std::string axis;
    float value;
};

// A letter or another sign of a font, by its number there, and where it is.
struct Glyph {
    int id;
    Vec2 at;
    int font = 0; // which one it is from: the font itself, or another that has letters it lacks
};

// Which way lines of text run: Arabic and Hebrew run to the left. Automatic: as the first
// letter of the line does. Names and numbers in it keep their own direction in any case.
enum class Direction { automatic, left_to_right, right_to_left };
Direction direction_of(std::string_view text); // of its first letter

// The bytes of a text that a cursor can stand before, and its end: not between a letter and
// its accents, or in the middle of a syllable in Hindi.
std::vector<std::size_t> cursor_stops(std::string_view text);

struct Scene; // see below

// A font:
//
//     gesso::Font font = gesso::Font::system("DejaVu Sans");
//     scene.text(font, "Hello", {20, 60}, 32, gesso::rgb(0x222222));
//
// Font::text turns text into a path instead, for outlines or other effects.
//
// It reads TrueType and OpenType files (.ttf, .otf, .ttc). Text is in UTF-8, in lines
// that end with \n. Letters join, become ligatures and are kerned as the font says, also
// in Arabic, Hindi and most other scripts of India. Sizes are the font's nominal ones, in
// pixels. Copies share the data.
class Font {
public:
    // These throw std::runtime_error if there is no such font. A file can hold several.
    static Font load(const std::string &file, int index = 0);
    explicit Font(std::vector<std::uint8_t> file, int index = 0);
    // An installed font, by the name of its family, in the closest style there is.
    // Without a name, a common one without serifs, or the file that the environment
    // variable GESSO_FONT names. This looks through all installed fonts: do it once.
    //
    // Letters that it lacks come from other installed fonts. GESSO_FONT can name several files,
    // with a ; between them; then no others are used, so that text looks the same everywhere.
    static Font system(const std::string &family = "", FontStyle style = {});
    // This font, with another one for the letters that it lacks, and then those that the other one
    // uses. Font::load("mine.ttf").with_fallback(Font::system()) shows everything that it can.
    Font with_fallback(const Font &other) const;

    // A variable font is one file with all weights, and maybe more. Font::system chooses what the
    // style asks for; from a file, the weight is the normal one. This is the font with others:
    //
    //     Font half_bold = font.vary({{"wght", 600}});
    //
    // Fonts without such an axis stay as they are. Keep the result, as any font.
    Font vary(const std::vector<AxisValue> &values) const;
    std::vector<FontAxis> axes() const; // empty if the font is not variable

    // The first line stands on the line that begins at start and goes to the right, also if
    // the text runs to the left.
    Path text(std::string_view text, Vec2 start, float size, Direction direction = Direction::automatic) const;
    std::vector<Glyph> glyphs(std::string_view text, Vec2 start, float size, Direction direction = Direction::automatic) const; // the same, in parts
    Path outline(const Glyph &glyph, float size) const;
    float width(std::string_view text, float size) const; // of the longest line
    // Breaks text into lines that are at most this wide, except for words that are wider,
    // and at each \n. Thai, Lao, Khmer and Burmese, which have no spaces between words, are broken
    // between syllables if a line has no space. The lines are parts of the text, without spaces at the end. In the
    // width that text has, its lines stay as they are.
    std::vector<std::string_view> lines(std::string_view text, float size, float width) const;
    float ascent(float size) const; // from the line that text stands on up to the highest letters
    float descent(float size) const; // and down to the lowest
    float line_height(float size) const; // from one line to the next
    bool has(char32_t character) const; // or a font that it falls back on; others appear as a box

    // For text fields. These are about one line, and x is 0 at its left end.
    float cursor(std::string_view line, std::size_t at, float size, Direction direction = Direction::automatic) const; // x before the character at this byte
    std::size_t byte_at(std::string_view line, float x, float size, Direction direction = Direction::automatic) const; // where a click puts the cursor
    struct Span { float left, right; };
    // Where the text between two bytes is. That can be several parts if it runs both ways.
    std::vector<Span> selection(std::string_view line, std::size_t from, std::size_t to, float size, Direction direction = Direction::automatic) const;
    bool operator==(const Font &) const = default; // whether it is a copy

private:
    struct Data;
    struct Others;
    struct Laid;
    Font() = default;
    const Data &data(int font) const;
    Laid lay_out(std::string_view line, bool to_the_left) const;
    void add_outline(const Glyph &glyph, float size, Path &path) const;
    // Draws the glyphs that have colors of their own, and takes them out.
    friend struct Scene;
    void draw_in_color(std::vector<Glyph> &glyphs, float size, const Paint &paint, const Affine &transform, Scene &scene) const;
    std::shared_ptr<const Data> data_;
    std::shared_ptr<Others> others_; // for letters that it lacks
};

// What is inside where contours overlap: everything, or every other layer.
enum class FillRule { nonzero, evenodd };

enum class Join { miter, round, bevel };
enum class Cap { butt, round, square };
struct Stroke {
    float width = 1;
    Join join = Join::miter;
    Cap cap = Cap::butt;
    float miter_limit = 4; // miters longer than this many widths become bevels
    // The lengths of a dash, the gap after it, the next dash and so on, over and over; without any,
    // the line is solid. An odd number of them is taken twice. Dashes have caps, so that those
    // of length 0 are dots if the caps are round. The offset is where in the pattern a line starts.
    std::vector<float> dashes = {};
    float dash_offset = 0;
};

struct Rect {
    Vec2 corner, size;
};

struct Shadow {
    Vec2 offset; // in pixels, as the blur
    float blur;  // as for Scene::begin_blur: half of what CSS calls the blur of a shadow
    Color color;
};

// What to draw, in order: later draws cover earlier ones. It is only data, so
// that every backend can render it.
struct Scene {
    struct Text { // instead of a path
        Font font;
        float size;
        std::vector<Glyph> glyphs;
    };
    struct Draw {
        Path path;
        Paint paint;
        Affine transform;
        FillRule rule = FillRule::nonzero;
        std::optional<Stroke> stroke; // fill if there is none
        std::optional<Rect> clip = {}; // nothing is drawn outside; in pixels, whatever the transform is
        std::optional<Text> text = {};
        // The draws between the start and the end of a group become one picture. A clipped group
        // shows that where the path, stroke or text would be drawn. The paint does not matter.
        // Blur_behind blurs what was drawn before it, in the same place.
        enum class Kind : std::uint8_t { shape, group, clipped_group, end_group, blur_behind } kind = Kind::shape;
        float opacity = 1; // of a group, as the two below
        float blur = 0;    // also for blur_behind
        std::optional<Shadow> shadow = {};
    };
    std::vector<Draw> draws;
    std::optional<Rect> clip = {}; // of the draws that the functions below add from now on

    void fill(Path path, Paint paint, const Affine &transform = {}, FillRule rule = FillRule::nonzero);
    void stroke(Path path, const Stroke &stroke, Paint paint, const Affine &transform = {});
    // Much faster than to fill Font::text, since renderers keep what small letters look like
    // from frame to frame. For that, letters up to 48 pixels are moved by up to 1/8 pixel.
    // Emoji are in color, if there is a font for them; from the paint they take only its alpha.
    // They are added as pictures. Font::text has no colors.
    void text(const Font &font, std::string_view text, Vec2 start, float size, Paint paint, const Affine &transform = {}, Direction direction = Direction::automatic);
    // To show it in another shape, fill that with a PicturePaint.
    void picture(const Picture &picture, Vec2 corner, Vec2 size, float alpha = 1, const Affine &transform = {});

    // What is added between these is drawn on its own first, and then shown as one thing: with an
    // opacity, so that parts of it do not shine through others, or only inside a shape. Groups
    // can contain groups. The clip above is faster, if a rectangle without a transform is enough.
    void begin_group(float opacity = 1);
    void begin_group(Path inside, float opacity = 1, const Affine &transform = {}, FillRule rule = FillRule::nonzero);
    // The group is blurred, by a Gaussian filter with this standard deviation in pixels, up to 300.
    // It is seen up to about three times as far away.
    void begin_blur(float blur);
    // The group has a shadow, in the shape of everything that is in it.
    void begin_shadow(const Shadow &shadow);
    void end_group(); // for all of these

    // Blurs what is there already, but only inside the shape: draw something translucent over it, and
    // it looks like frosted glass. In a group, only what the group has drawn so far is there. The
    // blur is that of begin_blur, but the shape has sharp edges, and nothing from outside of the
    // image or group gets into it.
    void blur_behind(Path inside, float blur, const Affine &transform = {}, FillRule rule = FillRule::nonzero);
};

// Pixels in rows from the top. Each has the bytes r, g, b, a in this order in
// memory (all systems that gesso supports are little-endian), with the alpha
// multiplied in.
struct Image {
    int width, height;
    std::vector<std::uint32_t> pixels;

    Image(int width, int height, Color background = {0, 0, 0, 0});
    std::uint32_t at(int x, int y) const {
        return pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)];
    }
    void clear(Color color);
    std::vector<std::uint8_t> encode_png() const;
    bool save_png(const std::string &file) const; // false if the file cannot be written
    // These read PNG and JPEG files, whatever their name is, and throw std::runtime_error if that
    // fails. Samples of 16 bits become 8, and color profiles are ignored. Photos are turned as the
    // camera says.
    static Image decode(const std::vector<std::uint8_t> &file);
    static Image load(const std::string &file);
};

// The color as a pixel of an image.
std::uint32_t to_pixel(Color c);

class Window; // of gesso_window.h

// A backend. Keep it for many frames: it reuses its memory. Colors are blended
// as they are, in sRGB, as browsers do.
class Renderer {
public:
    virtual ~Renderer() = default;
    virtual std::string name() const = 0; // for people, such as "CPU"
    // Draws the scene over what is in the image.
    virtual void render(const Scene &scene, Image &onto) = 0;
    // Shows the scene in a window, as Window::present() does. With a GPU, this is
    // faster than an image.
    virtual void show(const Scene &scene, Color background, Window &window) = 0;
};
std::unique_ptr<Renderer> cpu_renderer();
// These use the first GPU with Vulkan 1.3, OpenGL 3.3 or Direct3D 12, or the first
// device whose name contains the text. They throw std::runtime_error if there is
// none, or if the GPU fails later. OpenGL is for GPUs that are too old for Vulkan 1.3,
// and not there on Windows; Direct3D is only there.
std::unique_ptr<Renderer> vulkan_renderer(const std::string &device = "");
std::unique_ptr<Renderer> opengl_renderer(const std::string &device = "");
std::unique_ptr<Renderer> direct3d_renderer(const std::string &device = "");
std::vector<std::string> vulkan_devices(); // the names of all devices that can be used
std::vector<std::string> opengl_devices();
std::vector<std::string> direct3d_devices();
// The first that works: Direct3D 12, Vulkan, OpenGL, the CPU. The environment variable
// GESSO_RENDERER can choose: cpu, vulkan, opengl or direct3d; all but the first also
// with a device, as in vulkan:NVIDIA.
std::unique_ptr<Renderer> best_renderer();

} // namespace gesso
