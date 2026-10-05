#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include "Editor.h"
#include "ui/Ui.h"
#include <algorithm>
#include <cmath>
#include <cstring>

using namespace strip;

static const CGFloat kMargin = 24, kChipY = 108, kChipH = 56, kPanelY = 182, kPanelW = 1072, kPanelH = 560;
static NSString* ns(const char* s) { return [NSString stringWithUTF8String:s]; }

// ---------------------------------------------------------------- stage chip
// One stage in the signal path: a light that switches it, its name, and a little live readout. Clicking the name shows its panel.
@interface FXChip : NSView
@property (weak) id<FXHost> host;
@property (nonatomic) uint32_t stage;
@property (nonatomic) BOOL selected;
@property (copy) void (^onSelect)(uint32_t);
- (void)sync;
@end
@implementation FXChip {
    BOOL on_;
    Status status_;
    BOOL available_;
}
- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)event { (void)event; return YES; }
- (uint32_t)onParam {
    static const uint32_t ids[StageCount] {GateOn, EqOn, ProgramOn, AutoEqOn, OttOn, ClipOn};
    return ids[_stage];
}
- (void)setSelected:(BOOL)selected { if (_selected != selected) { _selected = selected; self.needsDisplay = YES; } }
- (void)setStage:(uint32_t)stage { _stage = stage; self.needsDisplay = YES; }
- (void)sync {
    const BOOL on = [_host valueFor:[self onParam]] >= .5;
    status_ = [_host status];
    on_ = on;
    self.needsDisplay = YES;
}
- (void)mouseDown:(NSEvent*)event {
    const NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
    [self.window makeFirstResponder:nil];
    if (p.x < 34) { [_host commit:[self onParam] value:on_ ? 0 : 1]; on_ = !on_; self.needsDisplay = YES; return; }
    if (_onSelect) _onSelect(_stage);
}
- (BOOL)isAccessibilityElement { return YES; }
- (NSAccessibilityRole)accessibilityRole { return NSAccessibilityButtonRole; }
- (NSString*)accessibilityLabel { return ns(stageNames[_stage]); }
- (id)accessibilityValue { return on_ ? @"on" : @"off"; }
- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    const NSRect b = self.bounds;
    NSColor* tint = uiColor(stageTint(_stage));
    [NSGraphicsContext saveGraphicsState];
    if (_selected) { auto* glow = [[NSShadow alloc] init]; glow.shadowColor = [tint colorWithAlphaComponent:.3]; glow.shadowBlurRadius = 10; glow.shadowOffset = NSZeroSize; [glow set]; }
    uiFillPanel(b, 12, _selected ? uiColor(kPanelHi) : uiColor(kPanel), _selected ? tint : uiColor(kLine));
    [NSGraphicsContext restoreGraphicsState];
    // the light
    const NSRect led = NSMakeRect(12, b.size.height/2-7, 14, 14);
    auto* dot = [NSBezierPath bezierPathWithOvalInRect:led];
    [NSGraphicsContext saveGraphicsState];
    if (on_) { auto* glow = [[NSShadow alloc] init]; glow.shadowColor = [tint colorWithAlphaComponent:.8]; glow.shadowBlurRadius = 8; glow.shadowOffset = NSZeroSize; [glow set]; }
    [(on_ ? tint : uiColor(kTrack)) setFill]; [dot fill];
    [NSGraphicsContext restoreGraphicsState];
    [uiColor(kBackground) setStroke]; dot.lineWidth = 1; [dot stroke];
    NSString* name = ns(stageNames[_stage]).uppercaseString;
    uiDrawText(name, NSMakeRect(38, 12, b.size.width-46, 14), 11, on_ ? uiColor(kText) : uiColor(kDim), NSFontWeightHeavy, 1.6, NSTextAlignmentLeft);
    // a little live readout under the name
    const CGFloat y = b.size.height-17, left = 38, width = b.size.width-52;
    if (_stage == GateStage) {
        const float gr = std::clamp(status_.gateReductionDb/60.f, 0.f, 1.f);
        uiFillPanel(NSMakeRect(left, y, width, 6), 3, uiColor(kBackground, .8), uiColor(kLine));
        if (gr > .01 && on_) { uiFillRect(NSMakeRect(left+1+(width-2)*(1-gr), y+1, (width-2)*gr, 4), [tint colorWithAlphaComponent:.9]); }
    } else if (_stage == OttStage) {
        for (int i = 0; i < 3; ++i) {
            const CGFloat w = (width-8)/3, x = left+i*(w+4);
            uiFillPanel(NSMakeRect(x, y, w, 6), 3, uiColor(kBackground, .8), uiColor(kLine));
            const float g = std::clamp(status_.ottBandDb[i]/24.f, -1.f, 1.f);
            if (std::abs(g) > .02 && on_) { uiFillRect(NSMakeRect(g > 0 ? x+w/2 : x+w/2+g*(w/2-1), y+1, std::abs(g)*(w/2-1), 4), [tint colorWithAlphaComponent:.9]); }
        }
    } else if (_stage == AutoEqStage) {
        const BOOL ok = status_.autoEqAvailable;
        uiDrawText(ok ? @"NEURAL · READY" : @"UNAVAILABLE", NSMakeRect(left, y-3, width, 11), 8, ok ? uiColor(kFaint) : uiColor(kRed), NSFontWeightBold, 1, NSTextAlignmentLeft);
    } else if (_stage == ClipStage) {
        uiDrawText(status_.clipOverDb > .05 && on_ ? [NSString stringWithFormat:@"CLIPPING %.1f dB", status_.clipOverDb] : @"ANTI-ALIASED", NSMakeRect(left, y-3, width, 11), 8, status_.clipOverDb > .05 && on_ ? tint : uiColor(kFaint), NSFontWeightBold, 1, NSTextAlignmentLeft);
    } else if (_stage == EqStage) {
        uiDrawText(@"3 BANKS · 2 VOICES", NSMakeRect(left, y-3, width, 11), 8, uiColor(kFaint), NSFontWeightBold, 1, NSTextAlignmentLeft);
    } else {
        uiDrawText(@"TUBE PROGRAM EQ", NSMakeRect(left, y-3, width, 11), 8, uiColor(kFaint), NSFontWeightBold, 1, NSTextAlignmentLeft);
    }
}
@end

// ---------------------------------------------------------------- the editor view
@interface FXView : NSView <FXHost> {
    EditorCallbacks cb_;
    Status status_;
    NSTimer* timer_;
    NSMutableArray<NSView*>* controls_;          // everything with a sync, in every panel
    NSMutableArray<NSDictionary*>* eqBound_;     // the EQ band controls, which follow the selected bank
    NSMutableArray<FXGraph*>* graphs_;
    FXChip* chips_[StageCount];
    NSView* panels_[StageCount];
    uint32_t shown_;
    NSInteger bank_;
    FXKnob* input_; FXKnob* output_; FXKnob* mix_;
    FXToggle* bypass_; FXToggle* autoGain_;
    FXPicker* gatePos_; FXPicker* ottPos_;
    FXMeter* inMeter_; FXMeter* outMeter_; FXMeter* gateMeter_; FXMeter* ottMeters_[3]; FXMeter* clipMeter_;
    FXEqGraph* eqGraph_;
    FXPicker* bankPicker_;
    NSTextField* footer_;
}
- (instancetype)initWithCallbacks:(EditorCallbacks)callbacks;
- (void)refresh;
- (void)start;
- (void)stop;
@end

@implementation FXView
- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)event { (void)event; return YES; }
- (BOOL)acceptsFirstResponder { return YES; }

// ---- host protocol
- (double)valueFor:(uint32_t)pid { return cb_.get && pid < ParamCount ? cb_.get(cb_.context, pid) : paramInfo(pid).initial; }
- (void)begin:(uint32_t)pid { if (cb_.edit) cb_.edit(cb_.context, pid, [self valueFor:pid], 1); }
- (void)set:(uint32_t)pid value:(double)value { if (cb_.edit) cb_.edit(cb_.context, pid, value, 0); }
- (void)end:(uint32_t)pid { if (cb_.edit) cb_.edit(cb_.context, pid, [self valueFor:pid], 2); }
- (void)commit:(uint32_t)pid value:(double)value { [self begin:pid]; [self set:pid value:value]; [self end:pid]; }
- (NSString*)textFor:(uint32_t)pid value:(double)value { char text[64]; formatValue(text, sizeof(text), pid, value); return ns(text); }
- (BOOL)parse:(NSString*)text for:(uint32_t)pid into:(double*)value { return parseValue(pid, text.UTF8String, *value); }
- (Status)status { return status_; }
- (void)autoEqCurve:(float*)out { if (cb_.autoEqCurve) cb_.autoEqCurve(cb_.context, out); else std::fill(out, out+AutoEq::curvePoints, 0.f); }
- (NSString*)autoEqError { return cb_.autoEqError ? ns(cb_.autoEqError(cb_.context)) : @""; }
- (Values)allValues { Values v; for (uint32_t i = 0; i < ParamCount; ++i) v[i] = [self valueFor:i]; return v; }

// ---- building blocks
- (FXKnob*)knob:(uint32_t)pid title:(NSString*)title stage:(uint32_t)stage at:(NSPoint)at in:(NSView*)parent compact:(BOOL)compact {
    FXKnob* knob = [[FXKnob alloc] initWithFrame:NSMakeRect(at.x, at.y, compact ? 76 : 100, compact ? 80 : 108)];
    knob.compact = compact; knob.host = self; knob.param = pid; knob.title = title; knob.tint = uiColor(stageTint(stage));
    [parent addSubview:knob]; [controls_ addObject:knob];
    return knob;
}
- (FXToggle*)toggle:(uint32_t)pid title:(NSString*)title stage:(uint32_t)stage frame:(NSRect)frame in:(NSView*)parent {
    FXToggle* t = [[FXToggle alloc] initWithFrame:frame];
    t.host = self; t.param = pid; t.title = title; t.tint = uiColor(stageTint(stage));
    [parent addSubview:t]; [controls_ addObject:t];
    return t;
}
- (FXPicker*)picker:(uint32_t)pid titles:(NSArray<NSString*>*)titles stage:(uint32_t)stage frame:(NSRect)frame in:(NSView*)parent spoken:(NSString*)spoken {
    FXPicker* p = [[FXPicker alloc] initWithFrame:frame];
    p.host = self; p.param = pid; p.titles = titles; p.tint = uiColor(stageTint(stage)); p.spoken = spoken;
    [parent addSubview:p]; [controls_ addObject:p];
    return p;
}
- (FXMenuField*)menu:(uint32_t)pid label:(NSString*)label stage:(uint32_t)stage frame:(NSRect)frame in:(NSView*)parent {
    int count = 0; const char* const* labels = choiceLabels(pid, count);
    NSMutableArray* titles = [NSMutableArray array];
    for (int i = 0; i < count; ++i) [titles addObject:ns(labels[i])];
    FXMenuField* m = [[FXMenuField alloc] initWithFrame:frame];
    m.host = self; m.param = pid; m.titles = titles; m.label = label; m.tint = uiColor(stageTint(stage)); m.spoken = label;
    [parent addSubview:m]; [controls_ addObject:m];
    return m;
}
- (FXMeter*)meterIn:(NSView*)parent frame:(NSRect)frame vertical:(BOOL)vertical bipolar:(BOOL)bipolar tint:(NSColor*)tint {
    FXMeter* m = [[FXMeter alloc] initWithFrame:frame];
    m.vertical = vertical; m.bipolar = bipolar; m.tint = tint;
    [parent addSubview:m];
    return m;
}
- (void)label:(NSString*)text in:(NSView*)parent at:(NSRect)frame stage:(uint32_t)stage {
    NSTextField* f = [NSTextField labelWithString:text.uppercaseString];
    f.frame = frame; f.font = [NSFont systemFontOfSize:9 weight:NSFontWeightHeavy]; f.textColor = uiColor(stageTint(stage), .9);
    [parent addSubview:f];
}

- (instancetype)initWithCallbacks:(EditorCallbacks)callbacks {
    self = [super initWithFrame:NSMakeRect(0, 0, Editor::width, Editor::height)];
    if (!self) return nil;
    cb_ = callbacks; shown_ = EqStage; bank_ = 0;
    controls_ = [NSMutableArray array]; eqBound_ = [NSMutableArray array]; graphs_ = [NSMutableArray array];
    self.wantsLayer = YES;
    NSColor* steel = uiColor(0xA9BCC8);

    // ---- header
    gatePos_ = [self picker:GatePos titles:@[@"GATE BEFORE EQ", @"GATE AFTER EQ"] stage:GateStage frame:NSMakeRect(kMargin, 68, 250, 24) in:self spoken:@"Gate position"];
    ottPos_ = [self picker:OttPos titles:@[@"OTT BEFORE EQ", @"OTT AFTER EQ"] stage:OttStage frame:NSMakeRect(kMargin+262, 68, 250, 24) in:self spoken:@"OTT position"];
    gatePos_.toolTip = @"Where the gate sits: before the EQ section, or after it."; ottPos_.toolTip = @"Where the OTT compressor sits: before the EQ section, or after it.";
    inMeter_ = [self meterIn:self frame:NSMakeRect(580, 30, 150, 11) vertical:NO bipolar:NO tint:steel];
    outMeter_ = [self meterIn:self frame:NSMakeRect(580, 54, 150, 11) vertical:NO bipolar:NO tint:uiColor(0x6FD6A8)];
    auto headerKnob = ^FXKnob*(uint32_t pid, NSString* title, CGFloat x) {
        FXKnob* k = [[FXKnob alloc] initWithFrame:NSMakeRect(x, 10, 72, 78)];
        k.compact = YES; k.host = self; k.param = pid; k.title = title; k.tint = steel;
        [self addSubview:k]; [controls_ addObject:k];
        return k;
    };
    input_ = headerKnob(Input, @"INPUT", 770); output_ = headerKnob(Output, @"OUTPUT", 850); mix_ = headerKnob(Mix, @"MIX", 930);
    autoGain_ = [[FXToggle alloc] initWithFrame:NSMakeRect(1010, 14, 90, 32)];
    autoGain_.host = self; autoGain_.param = AutoGain; autoGain_.title = @"AUTO GAIN"; autoGain_.tint = uiColor(0x6FD6A8);
    autoGain_.toolTip = @"Matches the loudness of the strip's output to the dry signal, so wet and dry compare at the same level.";
    [self addSubview:autoGain_]; [controls_ addObject:autoGain_];
    bypass_ = [[FXToggle alloc] initWithFrame:NSMakeRect(1010, 52, 90, 32)];
    bypass_.host = self; bypass_.param = Bypass; bypass_.title = @"BYPASS"; bypass_.tint = uiColor(kRed);
    bypass_.toolTip = @"Takes the dry signal around everything, smoothly.";
    [self addSubview:bypass_]; [controls_ addObject:bypass_];

    // ---- panels
    for (uint32_t s = 0; s < StageCount; ++s) {
        panels_[s] = [[FXFlipped alloc] initWithFrame:NSMakeRect(kMargin, kPanelY, kPanelW, kPanelH)];
        panels_[s].hidden = s != shown_;
        [self addSubview:panels_[s]];
    }
    [self buildGate:panels_[GateStage]]; [self buildEq:panels_[EqStage]]; [self buildProgram:panels_[ProgramStage]];
    [self buildAutoEq:panels_[AutoEqStage]]; [self buildOtt:panels_[OttStage]]; [self buildClip:panels_[ClipStage]];

    // ---- chips
    __weak FXView* weak = self;
    for (uint32_t s = 0; s < StageCount; ++s) {
        chips_[s] = [[FXChip alloc] initWithFrame:NSMakeRect(kMargin, kChipY, 156, kChipH)];
        chips_[s].host = self; chips_[s].stage = s; chips_[s].selected = s == shown_;
        chips_[s].onSelect = ^(uint32_t stage) { [weak showStage:stage]; };
        [self addSubview:chips_[s]];
    }
    footer_ = [NSTextField labelWithString:@""];
    footer_.frame = NSMakeRect(kMargin, Editor::height-30, 900, 16);
    footer_.font = [NSFont systemFontOfSize:9 weight:NSFontWeightMedium]; footer_.textColor = uiColor(kFaint);
    [self addSubview:footer_];
    [self refresh];
    return self;
}

- (void)showStage:(uint32_t)stage {
    shown_ = stage;
    for (uint32_t s = 0; s < StageCount; ++s) { panels_[s].hidden = s != stage; chips_[s].selected = s == stage; }
    [self refresh];
}

// ---- gate
- (void)buildGate:(NSView*)p {
    FXGateGraph* g = [[FXGateGraph alloc] initWithFrame:NSMakeRect(0, 0, 500, 480)]; g.host = self; [p addSubview:g]; [graphs_ addObject:g];
    gateMeter_ = [self meterIn:p frame:NSMakeRect(516, 10, 16, 446) vertical:YES bipolar:NO tint:uiColor(stageTint(GateStage))];
    [self label:@"GR" in:p at:NSMakeRect(512, 460, 30, 12) stage:GateStage];
    const struct { uint32_t id; NSString* title; } k[7] {{GateThreshold, @"THRESHOLD"}, {GateRange, @"RANGE"}, {GateAttack, @"ATTACK"}, {GateHold, @"HOLD"}, {GateRelease, @"RELEASE"}, {GateHysteresis, @"HYSTERESIS"}, {GateScHpf, @"SC HPF"}};
    for (int i = 0; i < 7; ++i) [self knob:k[i].id title:k[i].title stage:GateStage at:NSMakePoint(580+(i%4)*118, 40+(i/4)*170) in:p compact:NO];
    NSTextField* note = [NSTextField wrappingLabelWithString:@"Opens when the louder channel passes the threshold and shuts again below threshold minus the hysteresis, after the hold, so it does not chatter. Range is how far it turns the signal down when shut; the sidechain high-pass keeps rumble from holding it open. Both channels get the same gain. Level changes are smoothed in decibels, so a release is an even fade."];
    note.frame = NSMakeRect(580, 400, 470, 70); note.font = [NSFont systemFontOfSize:10]; note.textColor = uiColor(kFaint);
    [p addSubview:note];
}

// ---- EQ: one set of band controls, pointed at whichever bank is selected
- (void)buildEq:(NSView*)p {
    eqGraph_ = [[FXEqGraph alloc] initWithFrame:NSMakeRect(0, 0, kPanelW, 290)]; eqGraph_.host = self; [p addSubview:eqGraph_]; [graphs_ addObject:eqGraph_];
    __weak FXView* weak = self;
    bankPicker_ = [[FXPicker alloc] initWithFrame:NSMakeRect(0, 304, 300, 26)];
    bankPicker_.host = self; bankPicker_.param = ParamCount; bankPicker_.titles = @[@"STEREO", @"MID", @"SIDE"]; bankPicker_.tint = uiColor(stageTint(EqStage)); bankPicker_.spoken = @"EQ bank";
    bankPicker_.toolTip = @"Three independent banks: Stereo (left and right), Mid and Side. All three run together; this chooses which one the controls edit.";
    bankPicker_.onChange = ^(NSInteger bank) { [weak setBank:bank]; };
    [p addSubview:bankPicker_];
    [self picker:EqVoicing titles:@[@"CLASSIC", @"BROAD"] stage:EqStage frame:NSMakeRect(320, 304, 220, 26) in:p spoken:@"EQ voicing"].toolTip = @"Classic: a textbook cascade. Broad: wide bells and knee'd shelves fitted to measured console curves.";
    // Bands: title, then its knobs; the toggles sit under them.
    struct Band { const char* title; CGFloat width; std::vector<std::pair<EqKey, const char*>> knobs; std::vector<std::pair<EqKey, const char*>> toggles; };
    const std::vector<Band> bands {
        {"HPF", 96, {{HpfHz, "FREQ"}}, {{HpfOn, "ON"}}},
        {"LF", 176, {{LfGain, "GAIN"}, {LfHz, "FREQ"}}, {{LfBell, "BELL"}}},
        {"LMF", 254, {{LmfGain, "GAIN"}, {LmfHz, "FREQ"}, {LmfQ, "Q"}}, {}},
        {"HMF", 254, {{HmfGain, "GAIN"}, {HmfHz, "FREQ"}, {HmfQ, "Q"}}, {}},
        {"HF", 176, {{HfGain, "GAIN"}, {HfHz, "FREQ"}}, {{HfBell, "BELL"}}},
        {"LPF", 96, {{LpfHz, "FREQ"}}, {{LpfOn, "ON"}}},
    };
    CGFloat total = 0; for (const auto& b : bands) total += b.width;
    const CGFloat gap = (kPanelW-total)/(bands.size()-1);
    CGFloat x = 0;
    for (const auto& band : bands) {
        NSView* box = [[FXFlipped alloc] initWithFrame:NSMakeRect(x, 344, band.width, 168)];
        box.wantsLayer = YES; box.layer.cornerRadius = 12; box.layer.borderWidth = 1;
        box.layer.borderColor = uiColor(kLine).CGColor; box.layer.backgroundColor = uiColor(kPanel).CGColor;
        [p addSubview:box];
        [self label:ns(band.title) in:box at:NSMakeRect(12, 10, 80, 12) stage:EqStage];
        for (size_t i = 0; i < band.knobs.size(); ++i) {
            FXKnob* k = [self knob:eqParam(0, band.knobs[i].first) title:ns(band.knobs[i].second) stage:EqStage at:NSMakePoint(8+(CGFloat)i*80, 28) in:box compact:YES];
            [eqBound_ addObject:@{@"view": k, @"key": @(band.knobs[i].first)}];
        }
        for (size_t i = 0; i < band.toggles.size(); ++i) {
            FXToggle* t = [self toggle:eqParam(0, band.toggles[i].first) title:ns(band.toggles[i].second) stage:EqStage frame:NSMakeRect(10+(CGFloat)i*70, 124, 68, 30) in:box];
            [eqBound_ addObject:@{@"view": t, @"key": @(band.toggles[i].first)}];
        }
        x += band.width+gap;
    }
}
- (void)setBank:(NSInteger)bank {
    bank_ = bank; eqGraph_.bank = bank;
    for (NSDictionary* d in eqBound_) [d[@"view"] setValue:@(eqParam(static_cast<uint32_t>(bank), static_cast<EqKey>([d[@"key"] intValue]))) forKey:@"param"];
    [self refresh];
}

// ---- program EQ
- (void)buildProgram:(NSView*)p {
    FXProgramGraph* g = [[FXProgramGraph alloc] initWithFrame:NSMakeRect(0, 0, 560, 480)]; g.host = self; [p addSubview:g]; [graphs_ addObject:g];
    struct Column { const char* title; uint32_t menu; std::vector<std::pair<uint32_t, const char*>> knobs; };
    const std::vector<Column> columns {
        {"LOW", ProgramLowSel, {{ProgramLowBoost, "BOOST"}, {ProgramLowAtten, "ATTEN"}}},
        {"HIGH", ProgramHighSel, {{ProgramHighBoost, "BOOST"}, {ProgramBandwidth, "BANDWIDTH"}}},
        {"ATTEN", ProgramAttenSel, {{ProgramHighAtten, "ATTEN"}}},
    };
    CGFloat x = 590;
    for (const auto& c : columns) {
        [self label:ns(c.title) in:p at:NSMakeRect(x, 4, 100, 12) stage:ProgramStage];
        [self menu:c.menu label:@"" stage:ProgramStage frame:NSMakeRect(x, 24, 128, 26) in:p];
        for (size_t i = 0; i < c.knobs.size(); ++i) [self knob:c.knobs[i].first title:ns(c.knobs[i].second) stage:ProgramStage at:NSMakePoint(x+4, 64+(CGFloat)i*140) in:p compact:NO];
        x += 160;
    }
    NSTextField* note = [NSTextField wrappingLabelWithString:@"A passive tube program EQ, modelled from measured curves. Its low boost and attenuation interact, as they do on the device: boosting and cutting the same frequency together gives a shelf with a dip, not a flat sum. With every dial at 0 it is exactly the input."];
    note.frame = NSMakeRect(590, 392, 470, 70); note.font = [NSFont systemFontOfSize:10]; note.textColor = uiColor(kFaint);
    [p addSubview:note];
}

// ---- auto EQ
- (void)buildAutoEq:(NSView*)p {
    FXAutoEqGraph* g = [[FXAutoEqGraph alloc] initWithFrame:NSMakeRect(0, 0, kPanelW, 330)]; g.host = self; [p addSubview:g]; [graphs_ addObject:g];
    [self knob:AutoEqAmount title:@"AMOUNT" stage:AutoEqStage at:NSMakePoint(10, 350) in:p compact:NO];
    [self knob:AutoEqRange title:@"RANGE" stage:AutoEqStage at:NSMakePoint(130, 350) in:p compact:NO];
    [self label:@"CLASS" in:p at:NSMakeRect(270, 356, 100, 12) stage:AutoEqStage];
    [self picker:AutoEqClass titles:@[@"BASS", @"DRUMS", @"VOCALS", @"OTHER", @"FULL MIX"] stage:AutoEqStage frame:NSMakeRect(270, 378, 460, 28) in:p spoken:@"Auto EQ class"].toolTip = @"What the controller is told it is listening to. It picks the model trained for that kind of material.";
    [self toggle:AutoEqFreeze title:@"FREEZE" stage:AutoEqStage frame:NSMakeRect(750, 376, 100, 32) in:p].toolTip = @"Holds the curve it has now and stops listening.";
    NSTextField* note = [NSTextField wrappingLabelWithString:@"A small neural network per kind of material listens to the signal and decides what 64 bands should do to balance it; a zero-latency bank of minimum-phase filters applies that on each channel. It follows the program: change the material and the curve moves. Amount blends it in, Range scales how far it may go."];
    note.frame = NSMakeRect(270, 420, 780, 60); note.font = [NSFont systemFontOfSize:10]; note.textColor = uiColor(kFaint);
    [p addSubview:note];
    NSTextField* problem = [NSTextField wrappingLabelWithString:@""];
    problem.frame = NSMakeRect(270, 486, 780, 40); problem.font = [NSFont systemFontOfSize:10 weight:NSFontWeightSemibold]; problem.textColor = uiColor(kRed);
    problem.identifier = @"autoeq-problem";
    [p addSubview:problem];
}

// ---- OTT
- (void)buildOtt:(NSView*)p {
    FXOttGraph* g = [[FXOttGraph alloc] initWithFrame:NSMakeRect(0, 0, 640, 320)]; g.host = self; [p addSubview:g]; [graphs_ addObject:g];
    static NSString* const bands[3] {@"LOW", @"MID", @"HIGH"};
    static const unsigned bandTints[3] {0xFF8A7A, 0xF0C96B, 0x7CC4E8};
    for (int i = 0; i < 3; ++i) {
        ottMeters_[i] = [self meterIn:p frame:NSMakeRect(690+i*70, 20, 22, 270) vertical:YES bipolar:YES tint:uiColor(bandTints[i])];
        NSTextField* t = [NSTextField labelWithString:bands[i]]; t.frame = NSMakeRect(680+i*70, 296, 44, 12); t.alignment = NSTextAlignmentCenter;
        t.font = [NSFont systemFontOfSize:9 weight:NSFontWeightHeavy]; t.textColor = uiColor(bandTints[i]); [p addSubview:t];
    }
    [self label:@"BAND GAIN NOW" in:p at:NSMakeRect(690, 4, 200, 12) stage:OttStage];
    const struct { uint32_t id; NSString* title; } row1[8] {{OttDepth, @"DEPTH"}, {OttTime, @"TIME"}, {OttUpward, @"UPWARD"}, {OttDownward, @"DOWNWARD"}, {OttFloor, @"FLOOR"}, {OttIn, @"IN"}, {OttOut, @"OUT"}, {OttMix, @"MIX"}};
    for (int i = 0; i < 8; ++i) [self knob:row1[i].id title:row1[i].title stage:OttStage at:NSMakePoint(10+i*130, 328) in:p compact:NO];
    const struct { uint32_t id; NSString* title; } row2[5] {{OttLow, @"LOW GAIN"}, {OttMid, @"MID GAIN"}, {OttHigh, @"HIGH GAIN"}, {OttXLow, @"LOW / MID"}, {OttXHigh, @"MID / HIGH"}};
    for (int i = 0; i < 5; ++i) [self knob:row2[i].id title:row2[i].title stage:OttStage at:NSMakePoint(10+i*130, 444) in:p compact:NO];
    NSTextField* note = [NSTextField wrappingLabelWithString:@"Compression from both sides in three bands: above a threshold each band is turned down, below another it is turned up, so detail comes forward and peaks come back. Depth is how hard, Time how fast, Floor the level under which it will not lift the noise."];
    note.frame = NSMakeRect(930, 20, 130, 270); note.font = [NSFont systemFontOfSize:9.5]; note.textColor = uiColor(kFaint);
    [p addSubview:note];
}

// ---- clipper
- (void)buildClip:(NSView*)p {
    FXClipGraph* g = [[FXClipGraph alloc] initWithFrame:NSMakeRect(0, 0, 380, 380)]; g.host = self; [p addSubview:g]; [graphs_ addObject:g];
    clipMeter_ = [self meterIn:p frame:NSMakeRect(0, 392, 380, 12) vertical:NO bipolar:NO tint:uiColor(stageTint(ClipStage))];
    [self label:@"CLIPPED, DB OVER THE THRESHOLD" in:p at:NSMakeRect(0, 408, 300, 12) stage:ClipStage];
    const struct { uint32_t id; NSString* title; } row1[6] {{ClipThreshold, @"THRESHOLD"}, {ClipKnee, @"KNEE"}, {ClipBlend, @"MULTIBAND"}, {ClipTilt, @"TILT"}, {ClipXLow, @"LOW / MID"}, {ClipXHigh, @"MID / HIGH"}};
    for (int i = 0; i < 6; ++i) [self knob:row1[i].id title:row1[i].title stage:ClipStage at:NSMakePoint(410+i*110, 10) in:p compact:NO];
    const struct { uint32_t id; NSString* title; } row2[3] {{ClipWetGain, @"WET GAIN"}, {ClipMix, @"MIX"}, {ClipPcmCeiling, @"PCM CEILING"}};
    for (int i = 0; i < 3; ++i) [self knob:row2[i].id title:row2[i].title stage:ClipStage at:NSMakePoint(410+i*110, 140) in:p compact:NO];
    [self label:@"OVERSAMPLING" in:p at:NSMakeRect(410, 276, 120, 12) stage:ClipStage];
    [self menu:ClipOversample label:@"" stage:ClipStage frame:NSMakeRect(410, 296, 150, 26) in:p];
    [self toggle:ClipPcm title:@"PCM CLIP" stage:ClipStage frame:NSMakeRect(580, 292, 110, 32) in:p].toolTip = @"A final flat clip at the PCM ceiling, after everything: nothing goes over it.";
    [self toggle:ClipDelta title:@"DELTA" stage:ClipStage frame:NSMakeRect(700, 292, 110, 32) in:p].toolTip = @"Listen only to what the clipper removes.";
    NSTextField* note = [NSTextField wrappingLabelWithString:@"An anti-aliased clipper in the manner of Bitwig's Over. Threshold is where clipping starts and Knee how gently; Multiband blends clipping the whole signal with clipping three bands separately, and Tilt moves where it bites. It runs oversampled (the split, the clip and the mix all at the high rate), and the clip is anti-aliased on top of that."];
    note.frame = NSMakeRect(410, 340, 650, 70); note.font = [NSFont systemFontOfSize:10]; note.textColor = uiColor(kFaint);
    [p addSubview:note];
}

// ---- refresh
- (void)layoutChips {
    // The chips follow the signal path: the gate and the OTT either side of the EQs as their position switches say.
    const BOOL gateBefore = [self valueFor:GatePos] < .5, ottBefore = [self valueFor:OttPos] < .5;
    std::vector<uint32_t> order;
    if (gateBefore) order.push_back(GateStage);
    if (ottBefore) order.push_back(OttStage);
    order.push_back(EqStage); order.push_back(ProgramStage); order.push_back(AutoEqStage);
    if (!gateBefore) order.push_back(GateStage);
    if (!ottBefore) order.push_back(OttStage);
    order.push_back(ClipStage);
    const CGFloat width = 156, gap = (kPanelW-6*width)/5;
    for (size_t i = 0; i < order.size(); ++i) chips_[order[i]].frame = NSMakeRect(kMargin+static_cast<CGFloat>(i)*(width+gap), kChipY, width, kChipH);
}
- (void)refresh {
    if (cb_.status) cb_.status(cb_.context, &status_);
    [self layoutChips];
    for (NSView* c in controls_) {
        NSView* v = c; BOOL visible = YES;
        while (v && v != self) { if (v.hidden) { visible = NO; break; } v = v.superview; }
        if (visible) [(id)c sync];
    }
    for (uint32_t s = 0; s < StageCount; ++s) [chips_[s] sync];
    for (FXGraph* g in graphs_) { BOOL visible = !g.superview.hidden; if (visible) [g sync]; }
    inMeter_.value = static_cast<float>(std::clamp((20*std::log10(std::max<double>(status_.inputPeak, 1e-4))+60)/60, 0., 1.));
    outMeter_.value = static_cast<float>(std::clamp((20*std::log10(std::max<double>(status_.outputPeak, 1e-4))+60)/60, 0., 1.));
    inMeter_.tint = uiColor(0xA9BCC8);
    outMeter_.tint = status_.outputPeak > .98f ? uiColor(kRed) : uiColor(0x6FD6A8);
    gateMeter_.value = std::clamp(status_.gateReductionDb/std::max(static_cast<float>([self valueFor:GateRange]), 1.f), 0.f, 1.f);
    for (int i = 0; i < 3; ++i) ottMeters_[i].value = std::clamp(status_.ottBandDb[i]/30.f, -1.f, 1.f);
    clipMeter_.value = std::clamp(status_.clipOverDb/24.f, 0.f, 1.f);
    // The Auto EQ's complaint, if it has one.
    for (NSView* v in panels_[AutoEqStage].subviews)
        if ([v.identifier isEqualToString:@"autoeq-problem"]) ((NSTextField*)v).stringValue = status_.autoEqAvailable ? @"" : [NSString stringWithFormat:@"The Auto EQ could not start: %@. The rest of the strip works; this stage passes the signal through.", [self autoEqError]];
    footer_.stringValue = [NSString stringWithFormat:@"Zero latency · %u parameters · Auto EQ: %@", ParamCount, status_.autoEqAvailable ? @"ready (neural, 5 models)" : @"unavailable"];
}
- (void)start {
    if (timer_) return;
    __weak FXView* weak = self;
    timer_ = [NSTimer timerWithTimeInterval:1./30 repeats:YES block:^(NSTimer*) { [weak refresh]; }];
    [[NSRunLoop mainRunLoop] addTimer:timer_ forMode:NSRunLoopCommonModes];
}
- (void)stop { [timer_ invalidate]; timer_ = nil; }
- (void)dealloc { [timer_ invalidate]; }

- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    [uiColor(kBackground) setFill]; NSRectFill(self.bounds);
    uiDrawText(@"CHANNEL STRIP", NSMakeRect(kMargin, 14, 400, 30), 24, uiColor(kText), NSFontWeightHeavy, 4, NSTextAlignmentLeft);
    uiDrawText(@"GATE · EQ · PROGRAM EQ · NEURAL AUTO EQ · OTT · CLIPPER", NSMakeRect(kMargin+1, 46, 520, 12), 8.5, uiColor(kFaint), NSFontWeightSemibold, 1.6, NSTextAlignmentLeft);
    uiDrawText(@"IN", NSMakeRect(552, 28, 24, 12), 8, uiColor(kDim), NSFontWeightBold, 1.2, NSTextAlignmentLeft);
    uiDrawText(@"OUT", NSMakeRect(552, 52, 28, 12), 8, uiColor(kDim), NSFontWeightBold, 1.2, NSTextAlignmentLeft);
    // the arrows between the chips
    const CGFloat width = 156, gap = (kPanelW-6*width)/5;
    for (int i = 0; i < 5; ++i) uiDrawText(@"›", NSMakeRect(kMargin+(i+1)*width+i*gap, kChipY+14, gap, 28), 22, uiColor(kFaint), NSFontWeightLight, 0, NSTextAlignmentCenter);
}
@end

namespace strip {
class CocoaEditor final : public Editor {
public:
    explicit CocoaEditor(EditorCallbacks callbacks) { view_ = [[FXView alloc] initWithCallbacks:callbacks]; }
    ~CocoaEditor() override { [view_ stop]; [view_ removeFromSuperview]; view_ = nil; }
    bool setParent(void* parent) override {
        auto* host = (__bridge NSView*)parent;
        if (!host || !view_) return false;
        [view_ removeFromSuperview]; [host addSubview:view_]; return true;
    }
    void show(bool visible) override { view_.hidden = !visible; if (visible) [view_ start]; else [view_ stop]; }
    void* nativeView() const override { return (__bridge void*)view_; }
private:
    FXView* __strong view_;
};
Editor* Editor::create(EditorCallbacks callbacks) { return new CocoaEditor(callbacks); }
} // namespace strip
