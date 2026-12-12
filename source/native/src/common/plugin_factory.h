#ifndef PLUGIN_FACTORY_H
#define PLUGIN_FACTORY_H

#include "bmw_list.h"
#ifdef ID6_NATIVE_APP_ACCENT
#include "deck_accent.h"
#endif

struct PluginAppInfo {
    unsigned abiVersion;
    const char* name;
    const char* vendor;
    unsigned interfaceVersion;
    bmw::PluginApp* (*create)(bmw::IDispatcher&, const char*, const bmw::Bundle&, const bmw::Bundle&);
    void (*destroy)(bmw::PluginApp*);
};

#if defined(__arm__)
typedef char plugin_descriptor_size[(sizeof(PluginAppInfo)==24) ? 1 : -1];
typedef char plugin_base_size[(sizeof(bmw::PluginApp)==352) ? 1 : -1];
typedef char plugin_string_size[(sizeof(bmw::BasicString<char>)==4) ? 1 : -1];
#endif

#ifdef ID6_NATIVE_APP_ACCENT
template <class App>
class NativeAccentedApp : public App {
public:
    NativeAccentedApp(bmw::IDispatcher& dispatcher, bmw::BasicString<char> name, unsigned major, unsigned minor,
                     bmw::RHMIInterfaceVersion version, const bmw::Bundle& config, const bmw::Bundle& resources)
        : App(dispatcher, name, major, minor, version, config, resources) {}

    bool onInit() {
        if (!App::onInit()) return false;
        this->updateModel(id6_accent_model, bmw::ImageID(id6_native_accent_image()));
        return true;
    }
};
#endif

template <class App>
static bmw::PluginApp* create_app(bmw::IDispatcher& dispatcher, const char* name,
                                  const bmw::Bundle& config, const bmw::Bundle& resources) {
    bmw::RHMIInterfaceVersion version = {1};
#ifdef ID6_NATIVE_APP_ACCENT
    return new NativeAccentedApp<App>(dispatcher, bmw::BasicString<char>(name), 1u, 0u, version, config, resources);
#else
    return new App(dispatcher, bmw::BasicString<char>(name), 1u, 0u, version, config, resources);
#endif
}

static inline void destroy_app(bmw::PluginApp* app) { delete app; }

#endif
