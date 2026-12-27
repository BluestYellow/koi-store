#include "glass.h"

#ifdef STORE_WAYLAND_GLASS
#include <QGuiApplication>
#include <QWindow>
#include <QtGui/qguiapplication_platform.h>
#include <qpa/qplatformwindow_p.h>
#include <ui/popup_glass.h>
#include <ui/theme.h>
#include "cutefish-blur-client.h"

namespace {
struct GlassConnection {
    wl_registry *registry = nullptr;
    cutefish_surface_blur_v1 *blur = nullptr;
    uint32_t name = 0;

    void reset() {
        if (blur) cutefish_surface_blur_v1_destroy(blur);
        blur = nullptr;
        name = 0;
    }

    static void available(void *data,wl_registry *registry,uint32_t name,const char *type,uint32_t version) {
        auto &self = *static_cast<GlassConnection *>(data);
        if (self.blur || version < 1 || qstrcmp(type,cutefish_surface_blur_v1_interface.name) != 0) return;
        self.blur = static_cast<cutefish_surface_blur_v1 *>(
            wl_registry_bind(registry,name,&cutefish_surface_blur_v1_interface,1));
        self.name = name;
    }

    static void removed(void *data,wl_registry *,uint32_t name) {
        auto &self = *static_cast<GlassConnection *>(data);
        if (self.name == name) self.reset();
    }
};
GlassConnection connection;
}
#endif

namespace Controls {
void initializePopupGlass() {
#ifdef STORE_WAYLAND_GLASS
    auto app = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    if (!app || !app->display()) return;
    static const wl_registry_listener listener{GlassConnection::available,GlassConnection::removed};
    // Listen on Qt's connection. A wl_surface belongs to exactly one display.
    connection.registry = wl_display_get_registry(app->display());
    wl_registry_add_listener(connection.registry,&listener,&connection);
    QObject::connect(qGuiApp,&QGuiApplication::aboutToQuit,[] {
        connection.reset();
        wl_registry_destroy(connection.registry);
        connection.registry = nullptr;
    });
#endif
}

bool applyPopupGlass(QWindow *window,double radius) {
#ifdef STORE_WAYLAND_GLASS
    auto manager = connection.blur;
    if (!manager || !window || window->size().isEmpty()) return false;
    auto handle = window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
    auto surface = handle ? handle->surface() : nullptr;
    if (!surface) return false;

    // Qt commits these requests together with its next buffer. The compositor
    // uses the same logical outline for the lens, the edge and the shadow.
    cutefish_surface_blur_v1_set(manager,surface,0,0,window->width(),window->height(),qRound(radius));
    const auto g = cutefish::ui::popupGlass(cutefish::ui::Theme::current().darkMode);
    auto fixed = [](double v) { return wl_fixed_from_double(v); };
    cutefish_surface_blur_v1_set_glass_material(manager,surface,fixed(g.blurSigma),fixed(g.bevel),
        fixed(g.depth),fixed(g.ior),fixed(g.profile),fixed(g.displacement),fixed(g.chroma));
    cutefish_surface_blur_v1_set_glass_lighting(manager,surface,fixed(g.lightAngle),fixed(g.specularIntensity),
        fixed(g.shininess),fixed(g.sheen),fixed(g.ambientOcclusion),fixed(g.ambientOcclusionRadius));
    cutefish_surface_blur_v1_set_glass_tint(manager,surface,fixed(g.tintRed),fixed(g.tintGreen),
        fixed(g.tintBlue),fixed(g.tintAlpha));
    cutefish_surface_blur_v1_set_glass_saturation(manager,surface,fixed(g.saturation));
    cutefish_surface_blur_v1_set_glass_rim(manager,surface,fixed(g.rim));
    cutefish_surface_blur_v1_set_glass(manager,surface);
    return true;
#else
    (void)window;
    (void)radius;
    return false;
#endif
}
}
