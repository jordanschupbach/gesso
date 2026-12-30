// The least it takes: describe a scene, render it, save it.
#include "gesso.h"

using namespace gesso;

int main(int argc, char **argv) {
    Scene scene;
    scene.fill(Path().circle({250, 200}, 110), rgb(0xd1495b));
    scene.fill(Path().rounded_rect({250, 130}, {240, 160}, 24), rgb(0x00798c, 0.85f));
    scene.stroke(Path().move_to({110, 310}).cubic_to({230, 390}, {380, 250}, {530, 330}),
                 {.width = 14, .cap = Cap::round}, rgb(0xedae49));

    Image image(640, 420, rgb(0xfaf6ee));
    cpu_renderer()->render(scene, image);
    return image.save_png(argc > 1 ? argv[1] : "hello.png") ? 0 : 1;
}
