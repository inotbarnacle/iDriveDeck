#include "n57_dashboard.h"
#include "power_history.h"
#include "power_rpm_plot.h"

class PowerDeck : public N57Dashboard {
    PowerHistory recorded_,saved_;
    bool recording_;
    bool saved_review_;
    unsigned hidden_generation_;
    enum { LineCount=PowerRpmPlot::Segments*2 };
    int line_image_[LineCount],line_y_[LineCount],line_height_[LineCount];
    char graph_caption_[192];
    char measurement_status_[64];
    const char* savedPath() const { return "/var/opt/hmi/data/ID5/PowerDeck.last.csv"; }
    void recordingChanged() {
        setUnfocusedCollection(recording_);
        setViewVisible(1u,viewActive(1u));
    }
    void invalidateGraph() {
        for(unsigned i=0;i<LineCount;++i) line_image_[i]=line_y_[i]=line_height_[i]=-1;
        graph_caption_[0]=0;
    }
    void property(unsigned component,unsigned key,unsigned value) {
        bmw::Parcel parcel;parcel.writeUInt32(value);setProperty(component,key,parcel);
    }
    bool saveMeasurement() {
        recording_=false;
        recordingChanged();
        const bool have_data=recorded_.size()!=0;
        bool saved=have_data && recorded_.save(savedPath());
        snprintf(measurement_status_,sizeof measurement_status_,"%s",!have_data ? "No data to save" : saved ? "Measurement saved" : "Could not save measurement");
        label(measurement_status_);
        return saved;
    }
    bool startMeasurement(const bmw::Parcel&) {
        if (saved_review_ || !collectionEnabled() || !viewShown(1u)) return true;
        recorded_.clear();recording_=true;measurement_status_[0]=0;
        recordingChanged();render(bd_mono_ms());return true;
    }
    bool stopMeasurement(const bmw::Parcel&) { saveMeasurement();return true; }
    template <unsigned Key> bool savedActivity(const bmw::Map<unsigned,bmw::Variant>& event) {
        if (Key==4u) {
            bool value=false;
            if (!hmiStateBool(event,Key,value)) setCollectionEnabled(false);
            return true; // Saved review stays read-only underneath its native OPTIONS.
        }
        viewActivity(2u,Key,event);
        const bool show=viewShown(2u);
        bool value=false;
        setCollectionEnabled(hmiStateBool(event,Key,value) && !show);
        if (show) {
            if (recording_) saveMeasurement();
            saved_.clear();saved_.load(savedPath());
            invalidateGraph();
        }
        saved_review_=show;
        setViewVisible(2u,show,false);
        return true;
    }
    virtual void packetReceived(const bd_frame& frame) {
        PowerPoint sample;
        if (!powerPointFromFrame(frame,bd_mono_ms(),sample)) return;
        if (recording_) {
            recorded_.push(sample);
            if (recorded_.size()==PowerHistory::Capacity) saveMeasurement();
        }
    }
    virtual void viewChanged(bool show) {
        ++hidden_generation_;
        if (!show && recording_) {
            bmw::Parcel data;data.writeUInt32(0x50575356u);data.writeUInt32(hidden_generation_);
            post(bmw::Message(0x40000003u,data),1000u);
        }
    }
    void graphLine(unsigned index,unsigned component,unsigned model,int asset,int y,int height) {
        if (y!=line_y_[index]) { property(component,21u,static_cast<unsigned>(y));line_y_[index]=y; }
        if (height!=line_height_[index]) { property(component,10u,static_cast<unsigned>(height));line_height_[index]=height; }
        if (asset!=line_image_[index]) { updateModel(model,bmw::ImageID(static_cast<unsigned>(asset)));line_image_[index]=asset; }
    }
    void graphCaption(unsigned model,const char* text) {
        if (strcmp(text,graph_caption_)) {
            updateModel(model,bmw::BasicString<char>(text));
            snprintf(graph_caption_,sizeof graph_caption_,"%s",text);
        }
    }
    void drawSavedGraph() {
        if (*graph_caption_) return; /* The loaded CSV is immutable while review is open. */
        PowerRpmPlot plot;plot.build(saved_);
        for(unsigned series=0;series<2;++series) for(unsigned line=0;line<PowerRpmPlot::Segments;++line) {
            const unsigned i=series*PowerRpmPlot::Segments+line;
            int a=0,b=0,asset=64202,y=PowerRpmPlot::Top,height=3;
            if (plot.segment(series,line,a,b)) {
                asset=63000+static_cast<int>(series)*(PowerRpmPlot::Height*2+1)+(b-a)+PowerRpmPlot::Height;
                y+=a<b ? a : b;height=abs(b-a)+3;
            }
            graphLine(i,4000u+i,2400u+i,asset,y,height);
        }
        updateModel(2499u,bmw::ImageID(64300u));
        char caption[192];
        if (!saved_.size()) snprintf(caption,sizeof caption,"No saved measurement");
        else if (!plot.validRun) snprintf(caption,sizeof caption,"Need a continuous rise in RPM");
        else if (!plot.drawableSegments()) snprintf(caption,sizeof caption,"Not enough RPM coverage");
        else if (plot.peakKw>plot.kwMax)
            snprintf(caption,sizeof caption,
                     "Peaks: %.0f Nm @ %.0f RPM | %.0f kW / %.0f PS (off scale)",
                     plot.peakNm,plot.peakNmRpm,plot.peakKw,
                     PowerRpmPlot::metricHorsepower(plot.peakKw));
        else snprintf(caption,sizeof caption,
                      "Peaks: %.0f Nm @ %.0f RPM | %.0f kW / %.0f PS @ %.0f RPM",
                      plot.peakNm,plot.peakNmRpm,plot.peakKw,
                      PowerRpmPlot::metricHorsepower(plot.peakKw),plot.peakKwRpm);
        graphCaption(2500u,caption);
    }
    virtual void render(uint64_t now) {
        const unsigned signals[]={BD_RPM,BD_TORQUE,BD_POWER};
        bool any=false;
        for (unsigned i=0;i<3;++i) {
            double value=0;
            char text[16];
            if (available(signals[i],now,value)) {
                any=true;
                snprintf(text,sizeof text,i==2 ? "%.1f" : "%.0f",value);
            } else strcpy(text,"--");
            digits(60u+i*10u,6u,text,60010u);
        }
        double power=0;
        char horsepower[16];
        if (available(BD_POWER,now,power)) snprintf(horsepower,sizeof horsepower,"%.0f",PowerRpmPlot::metricHorsepower(power));
        else strcpy(horsepower,"--");
        digits(90u,6u,horsepower,60010u);
        if (recording_) label(any ? "REC | Recording" : "REC | No valid data");
        else if (*measurement_status_) label(measurement_status_);
        else label(any ? "Calculated from DDE torque" : "Data unavailable");
        if (saved_review_) drawSavedGraph();
    }
public:
    // Only an explicit recording keeps polling through native OPTIONS or a visible preview.
    PowerDeck(bmw::IDispatcher& d,bmw::BasicString<char> name,unsigned major,unsigned minor,
                bmw::RHMIInterfaceVersion version,const bmw::Bundle& config,const bmw::Bundle& resources)
        : N57Dashboard(d,name,major,minor,version,config,resources,
              "/var/opt/hmi/data/ID5/Plugins/PowerDeck/boostdeck-collector-qnx",
              "/var/opt/hmi/data/ID5/Plugins/PowerDeck/gateway-ip.txt",42872u,
              BD_BIT(BD_RPM)|BD_BIT(BD_TORQUE)|BD_BIT(BD_POWER)),recording_(false),saved_review_(false),hidden_generation_(0) { measurement_status_[0]=0;invalidateGraph(); }
    virtual bool onFinalize() {
        if (recording_ && recorded_.size()) recorded_.save(savedPath());
        recording_=false;
        return N57Dashboard::onFinalize();
    }
    virtual bool invokeDataUpdate(unsigned key,const bmw::Parcel& data) {
        if (key!=0x50575356u) return N57Dashboard::invokeDataUpdate(key,data);
        unsigned generation;
        if (data.readUInt32(generation) && generation==hidden_generation_ && !visible_ && recording_) saveMeasurement();
        return true;
    }
    virtual bool onInit() {
        recorded_.clear();saved_.clear();recording_=false;saved_review_=false;measurement_status_[0]=0;invalidateGraph();
        if (!N57Dashboard::onInit()) return false;
        typedef bmw::Delegate<bool,const bmw::Parcel&> Action;
        Action action;action.m_obj=this;
        action.m_exec=&Action::execImpl<PowerDeck,&PowerDeck::startMeasurement>;addHandler(160u,action);
        action.m_exec=&Action::execImpl<PowerDeck,&PowerDeck::stopMeasurement>;addHandler(161u,action);
        typedef bmw::Delegate<bool,const bmw::Map<unsigned,bmw::Variant>&> StateAction;
        StateAction state;state.m_obj=this;
        state.m_exec=&StateAction::execImpl<PowerDeck,&PowerDeck::savedActivity<23> >;addHandlerWithMap(111u,11u,state);
        state.m_exec=&StateAction::execImpl<PowerDeck,&PowerDeck::savedActivity<4> >;addHandlerWithMap(111u,1u,state);
        return true;
    }
};

extern "C" {
PluginAppInfo pluginAppInfo={1,"PowerDeck","N57",1,create_app<PowerDeck>,destroy_app};
}
