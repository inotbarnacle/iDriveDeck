#ifndef ID6_COMPANION_SURFACE_H
#define ID6_COMPANION_SURFACE_H

#include "surface_session.h"
#include "xdrive_status.h"
#include "companions.h"
#include "gauge_core.h"
#include <stdlib.h>

class CompanionSurface {
    enum { pollKey=0x49443643u, updateKey=0x49443655u, routeCount=256 };
    struct Route {
        CompanionSurface *screen;
        unsigned page, selection, remembered;
        bool handle(const bmw::Parcel& data) {
            if (selection) {
                if (ID6_MENU_SURFACE==surface_hud || ID6_MENU_SURFACE==surface_xdrive)
                    screen->rememberSelection(page,selection);
                if (screen->active_!=page) return true;
                screen->selected_=selection;
            } else {
                bool focused;
                if (!data.readBool(focused)) return true;
                screen->focus(page,focused);
                return true;
            }
            screen->draw();
            screen->schedule();
            return true;
        }
    };
    bmw::PluginApp *app_;
    SurfaceSession renderer_;
    Route routes_[routeCount];
    unsigned used_, active_, selected_;
    bool queued_, updateQueued_;
    char models_[128][96];
    char mainStatus_[96];
    XDriveStatus xdriveStatus_;

    void draw() {
        renderer_.reap();
        if (!active_ && !renderer_.running()) return;
        const uint64_t now = bd_mono_ms();
        surface_state state;
        memset(&state,0,sizeof state);
        state.magic=surface_magic;
        state.page=active_ ? ID6_MENU_SURFACE : surface_hidden;
        state.selection=active_ ? selected_ : ID6_MENU_SURFACE;
        state.launch_mode=active_;
        if (active_) {
            const companion_page *page=companion_lookup(ID6_MENU_SURFACE,active_);
            if (page && page->status_model<128)
                snprintf(state.status,sizeof state.status,"%s",models_[page->status_model]);
            if (ID6_MENU_SURFACE==surface_mg && active_==100 && mainStatus_[0])
                snprintf(state.status,sizeof state.status,"%s",mainStatus_);
            if (ID6_MENU_SURFACE==surface_hybrid) {
                for (unsigned i=0;i<8;++i) {
                    const char *value=models_[50+i];
                    snprintf(state.values[i],sizeof state.values[i],"%.*s",
                             static_cast<int>(sizeof state.values[i])-1,value);
                }
            }
            if (ID6_MENU_SURFACE==surface_xdrive) {
                snprintf(state.xdrive.mode,sizeof state.xdrive.mode,"%.35s",models_[51]);
                snprintf(state.xdrive.controller,sizeof state.xdrive.controller,"%.71s",models_[52]);
                xdriveStatus_.copyTo(state);
            }
            if (ID6_MENU_SURFACE==surface_sport || ID6_MENU_SURFACE==surface_dpf) {
                for (unsigned i=0;i<9;++i)
                    snprintf(state.values[i],sizeof state.values[i],"%.*s",
                             static_cast<int>(sizeof state.values[i])-1,models_[50+i]);
            }
            if (ID6_MENU_SURFACE==surface_sport && active_==100) {
                // The renderer uses the main power/torque fields; its unused alternate-power slot carries peak G.
                snprintf(state.values[2],sizeof state.values[2],"%.*s",
                         static_cast<int>(sizeof state.values[2])-1,models_[69]);
                char *lateralEnd, *longitudinalEnd;
                const double lateral = strtod(models_[59],&lateralEnd);
                const double longitudinal = strtod(models_[68],&longitudinalEnd);
                state.road_has_scene = lateralEnd!=models_[59] && longitudinalEnd!=models_[68] &&
                    lateral >= -10 && lateral <= 10 && longitudinal >= -10 && longitudinal <= 10;
                if (state.road_has_scene) {
                    state.road_lane = static_cast<unsigned>((lateral+10)*100);
                    state.road_altitude = static_cast<unsigned>((longitudinal+10)*100);
                }
            }
            if (ID6_MENU_SURFACE==surface_hud) {
                for (unsigned model=50;model<=65;++model)
                    if (!strcmp(models_[model],"1")) state.lamps |= 1u << (model-50);
                unsigned secondary=active_==185 || active_==103 ? 59 : 0;
                if (secondary)
                    snprintf(state.values[0],sizeof state.values[0],"%.*s",
                             static_cast<int>(sizeof state.values[0])-1,models_[secondary]);
            }
            if (ID6_MENU_SURFACE==surface_dpf && active_==100)
                snprintf(state.status,sizeof state.status,"%.44s  |  %.44s",models_[56],models_[60]);
            if (!renderer_.open("/var/opt/hmi/data/ID5/Plugins/ID6LibraryLab", now)) return;
            if (ID6_MENU_SURFACE==surface_sport) {
                state.reserved |= surface_sport_extended;
                if (renderer_.wide()) state.reserved |= surface_sport_wide;
            }
        }
        renderer_.sendState(state,now);
    }

    void post(unsigned key, unsigned delay) {
        bmw::Parcel data;
        data.writeUInt32(key);
        app_->post(bmw::Message(0x40000003u,data),delay);
    }

    void schedule() {
        if (!app_ || (!active_ && !renderer_.running()) || queued_) return;
        queued_=true;
        post(pollKey,100u);
    }

    // RHMI restores the originating button on BACK without another select event.
    // The xDrive owner handles main-page focus itself, so use its status route.
    static unsigned selectionAnchor(unsigned page) {
        return ID6_MENU_SURFACE==surface_xdrive ? xdrive_status_select+page : 0;
    }

    void rememberSelection(unsigned page,unsigned selection) {
        for (unsigned i=0;i<used_;++i)
            if (routes_[i].page==page && routes_[i].selection==selectionAnchor(page)) {
                routes_[i].remembered=selection;
                return;
            }
    }

    unsigned previousSelection(unsigned page) const {
        for (unsigned i=0;i<used_;++i)
            if (routes_[i].page==page && routes_[i].selection==selectionAnchor(page)) return routes_[i].remembered;
        return 0;
    }

    void registerRoute(unsigned page, unsigned selection) {
        if (used_==routeCount) return;
        Route& route=routes_[used_++];
        route.screen=this;
        route.page=page;
        route.selection=selection;
        route.remembered=0;
        typedef bmw::Delegate<bool,const bmw::Parcel&> Handler;
        Handler action;
        action.m_obj=&route;
        action.m_exec=&Handler::execImpl<Route,&Route::handle>;
        if (selection) app_->addHandler(selection,action);
        else app_->addHandler(page,1u,action);
    }

public:
    CompanionSurface() : app_(0),used_(0),active_(0),selected_(0),queued_(false),updateQueued_(false) {
        memset(models_,0,sizeof models_);
        mainStatus_[0]=0;
    }

    void bind(bmw::PluginApp& owner, unsigned ownerFocus = 0, unsigned secondOwnerFocus = 0) {
        app_=&owner;
        used_=0;
        for (unsigned i=0;i<sizeof companion_pages/sizeof companion_pages[0];++i) {
            const companion_page& page=companion_pages[i];
            if (page.kind!=ID6_MENU_SURFACE) continue;
            if (ID6_MENU_SURFACE==surface_xdrive)
                registerRoute(page.id,xdrive_status_select+page.id);
            if (page.id!=ownerFocus && page.id!=secondOwnerFocus) registerRoute(page.id,0);
            for (unsigned offset=0;offset<page.count;++offset)
                registerRoute(page.id,companion_buttons[page.first+offset].select);
        }
    }

    void focus(unsigned page, bool focused) {
        if (focused && ID6_MENU_SURFACE==surface_sport && page==111) {
            // The saved graph is a native RHMI page; the overlay must leave it visible.
            active_=0;
            draw();
            return;
        }
        if (focused) {
            const companion_page *detail=companion_lookup(ID6_MENU_SURFACE,page);
            active_=page;
            selected_=(ID6_MENU_SURFACE==surface_hud || ID6_MENU_SURFACE==surface_xdrive)
                ? previousSelection(page) : 0;
            if (!selected_ && detail && detail->count) selected_=companion_buttons[detail->first].select;
        } else if (active_==page) {
            active_=0;
        }
        draw();
        schedule();
    }

    void update(unsigned model, const char *value) {
        if (ID6_MENU_SURFACE==surface_xdrive && model==50) {
            xdriveStatus_.update(value);
        } else {
            if (model>=128 || !strcmp(models_[model],value)) return;
            snprintf(models_[model],sizeof models_[model],"%s",value);
            for (char *p=models_[model];*p;++p)
                if (*p=='\r' || *p=='\n') *p=' ';
        }
        if (ID6_MENU_SURFACE==surface_mg && (model==50 || model==51))
            snprintf(mainStatus_,sizeof mainStatus_,"%s",models_[model]);
        if (app_ && active_ && !updateQueued_) {
            updateQueued_ = true;
            post(updateKey,1u);
        }
    }

    bool poll(unsigned key) {
        if (key == updateKey) {
            updateQueued_=false;
            if (active_) draw();
            return true;
        }
        if (key!=pollKey) return false;
        queued_=false;
        draw();
        schedule();
        return true;
    }

    void close() {
        active_=0;
        draw();
        renderer_.closeChannel();
    }
};

#endif
