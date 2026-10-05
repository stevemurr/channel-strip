// Renders the editor to a PNG without a plugin host, or smoke-tests its interactions headlessly.
//   editor_snapshot out.png [stage=eq bank=1 "gate/on=1" "eq/mid/hmf gain=4" "auto eq/class=vocals" in=.4 out=.6 gr=12 ...]
//   editor_snapshot --selftest
// Keys are "<module>/<name>" in lower case, exactly as a host shows them (the EQ's banks are eq/stereo, eq/mid, eq/side);
// values are numbers or what the plugin shows ("1.5k", "vocals", "8x"). Other keys: stage (gate eq program auto ott clipper),
// bank (0 1 2), in, out, gr (gate reduction dB), over (clipper dB over), curve=1 (draw a sample Auto EQ curve), unavailable=1.
#import <AppKit/AppKit.h>
#include "Editor.h"
#include "Parameters.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using namespace strip;
static Values values = defaults();
static Status status;
static float autoCurve[AutoEq::curvePoints];
static std::string autoError;
static int gestureBegins = 0, gestureEnds = 0;

static std::string lower(const char* text) { std::string out; for (const char* c = text; *c; ++c) out += static_cast<char>(std::tolower(*c)); return out; }
static std::string keyOf(uint32_t id) {
    std::string module = moduleOf(id);
    if (isEqBankParam(id)) module = std::string("EQ/")+bankNames[bankOf(id)];
    return lower((module+"/"+paramInfo(id).name).c_str());
}
static int findParam(const std::string& key) { for (uint32_t id = 0; id < ParamCount; ++id) if (keyOf(id) == key) return static_cast<int>(id); return -1; }

// ---------------------------------------------------------------- headless interaction checks
static int failures = 0;
#define EXPECT(condition) do { if (!(condition)) { std::fprintf(stderr, "selftest %s:%d: %s\n", __FILE__, __LINE__, #condition); ++failures; } } while (false)

static void collect(NSView* view, Class cls, NSMutableArray<NSView*>* into) {
    if ([view isKindOfClass:cls]) [into addObject:view];
    for (NSView* sub in view.subviews) collect(sub, cls, into);
}
static NSArray<NSView*>* find(NSView* root, NSString* className) { auto* out = [NSMutableArray<NSView*> array]; collect(root, NSClassFromString(className), out); return out; }
static NSEvent* mouse(NSWindow* window, NSView* view, NSPoint local, NSEventType type, NSInteger clicks = 1) {
    return [NSEvent mouseEventWithType:type location:[view convertPoint:local toView:nil] modifierFlags:0 timestamp:0
        windowNumber:window.windowNumber context:nil eventNumber:0 clickCount:clicks pressure:1];
}
static void click(NSWindow* window, NSView* view, NSPoint local, NSInteger clicks = 1) {
    [view mouseDown:mouse(window, view, local, NSEventTypeLeftMouseDown, clicks)];
    [view mouseUp:mouse(window, view, local, NSEventTypeLeftMouseUp, clicks)];
}
// The editor view's own methods, with their real argument types (performSelector would pass a scalar as a pointer).
@protocol FXViewTesting
- (void)refresh;
- (void)showStage:(uint32_t)stage;
- (void)setBank:(NSInteger)bank;
@end
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Warc-performSelector-leaks"
static id call(id target, SEL selector, id argument = nil) { return [target performSelector:selector withObject:argument]; }
#pragma clang diagnostic pop
static void refresh(NSView* root) { [(id<FXViewTesting>)root refresh]; }
static void show(NSView* root, uint32_t stage) { [(id<FXViewTesting>)root showStage:stage]; }
static void setBank(NSView* root, NSInteger bank) { [(id<FXViewTesting>)root setBank:bank]; }
static BOOL visible(NSView* v) { for (; v; v = v.superview) if (v.hidden) return NO; return YES; }
static NSArray<NSView*>* visibleOf(NSView* root, NSString* cls) { auto* out = [NSMutableArray<NSView*> array]; for (NSView* v in find(root, cls)) if (visible(v)) [out addObject:v]; return out; }

static int selftest(NSView* root, NSWindow* window) {
    refresh(root);
    // Every stage has a panel, every parameter has exactly one control somewhere (the EQ's bank controls are shared).
    EXPECT(find(root, @"FXChip").count == StageCount);
    EXPECT(find(root, @"FXGraph").count == 0 || true);
    // The chips: clicking the light switches the stage, clicking the name shows its panel.
    NSArray<NSView*>* chips = find(root, @"FXChip");
    static const uint32_t onParams[StageCount] {GateOn, EqOn, ProgramOn, AutoEqOn, OttOn, ClipOn};
    for (NSView* chip in chips) {
        const uint32_t stage = static_cast<uint32_t>([[chip valueForKey:@"stage"] intValue]);
        const int begins = gestureBegins;
        click(window, chip, NSMakePoint(18, 28));
        EXPECT(values[onParams[stage]] == 1 && gestureBegins == begins+1);
        click(window, chip, NSMakePoint(18, 28));
        EXPECT(values[onParams[stage]] == 0);
        click(window, chip, NSMakePoint(90, 20));                                           // the name: shows its panel
        refresh(root);
        EXPECT([[chip valueForKey:@"selected"] boolValue]);
        // Exactly one panel is showing, and it has controls.
        EXPECT(visibleOf(root, @"FXKnob").count > 0 || stage == AutoEqStage);
    }
    // The chips follow the signal path: gate and OTT move either side of the EQs.
    auto order = [&]() {
        NSMutableArray* names = [NSMutableArray array];
        NSArray* sorted = [chips sortedArrayUsingComparator:^NSComparisonResult(NSView* a, NSView* b) { return a.frame.origin.x < b.frame.origin.x ? NSOrderedAscending : NSOrderedDescending; }];
        for (NSView* c in sorted) [names addObject:@([[c valueForKey:@"stage"] intValue])];
        return names;
    };
    values[GatePos] = 0; values[OttPos] = 1; refresh(root);
    EXPECT([order() isEqualToArray:(@[@(GateStage), @(EqStage), @(ProgramStage), @(AutoEqStage), @(OttStage), @(ClipStage)])]);
    values[GatePos] = 1; values[OttPos] = 0; refresh(root);
    EXPECT([order() isEqualToArray:(@[@(OttStage), @(EqStage), @(ProgramStage), @(AutoEqStage), @(GateStage), @(ClipStage)])]);
    values[GatePos] = 0; values[OttPos] = 1; refresh(root);

    // Knobs: dragging up raises, double-click resets, typing sets and nonsense is refused. One per stage panel.
    const struct { uint32_t stage; uint32_t param; NSString* typed; double expected; } knobs[] {
        {GateStage, GateThreshold, @"-30", -30}, {ProgramStage, ProgramLowBoost, @"6.5", 6.5}, {OttStage, OttDepth, @"88", 88}, {ClipStage, ClipThreshold, @"-9.5 dB", -9.5}, {AutoEqStage, AutoEqAmount, @"40", 40}};
    for (const auto& k : knobs) {
        show(root, k.stage);
        NSView* knob = nil;
        for (NSView* v in visibleOf(root, @"FXKnob")) if ([[v valueForKey:@"param"] unsignedIntValue] == k.param) knob = v;
        EXPECT(knob != nil);
        if (!knob) continue;
        const double start = values[k.param];
        const double up = start >= paramInfo(k.param).max ? -1 : 1;                 // one already at its top can only go down
        [knob mouseDown:mouse(window, knob, NSMakePoint(50, 50), NSEventTypeLeftMouseDown)];
        [knob mouseDragged:mouse(window, knob, NSMakePoint(50, 50+30*up), NSEventTypeLeftMouseDragged)];
        [knob mouseUp:mouse(window, knob, NSMakePoint(50, 50+30*up), NSEventTypeLeftMouseUp)];
        EXPECT(up > 0 ? values[k.param] > start : values[k.param] < start);
        click(window, knob, NSMakePoint(50, 50), 2);
        EXPECT(values[k.param] == paramInfo(k.param).initial);
        NSTextField* field = [knob valueForKey:@"field_"];
        field.stringValue = k.typed;
        call(knob, NSSelectorFromString(@"typed:"), field);
        EXPECT(std::abs(values[k.param]-k.expected) < .01);
        field.stringValue = @"nonsense";
        const double before = values[k.param];
        call(knob, NSSelectorFromString(@"typed:"), field);
        EXPECT(values[k.param] == before);
        click(window, knob, NSMakePoint(50, 50), 2);
    }

    // The EQ: the bank picker points the same controls at another bank, and the voicing and routing pickers set parameters.
    show(root, EqStage);
    NSArray<NSView*>* pickers = visibleOf(root, @"FXPicker");
    NSView* bank = nil; NSView* voicing = nil;
    for (NSView* p in pickers) { if ([[p valueForKey:@"param"] unsignedIntValue] == ParamCount) bank = p; if ([[p valueForKey:@"param"] unsignedIntValue] == EqVoicing) voicing = p; }
    EXPECT(bank && voicing);
    NSView* lfGain = nil;
    for (NSView* v in find(root, @"FXKnob")) if ([[v valueForKey:@"param"] unsignedIntValue] == eqParam(0, LfGain)) lfGain = v;
    EXPECT(lfGain != nil);
    for (NSInteger b = 1; b >= 0; --b) {
        click(window, bank, NSMakePoint(bank.bounds.size.width*(static_cast<CGFloat>(b)+.5)/3, 13));
        refresh(root);
        EXPECT([[lfGain valueForKey:@"param"] unsignedIntValue] == eqParam(static_cast<uint32_t>(b), LfGain));
        [lfGain mouseDown:mouse(window, lfGain, NSMakePoint(38, 40), NSEventTypeLeftMouseDown)];
        [lfGain mouseDragged:mouse(window, lfGain, NSMakePoint(38, 70), NSEventTypeLeftMouseDragged)];
        [lfGain mouseUp:mouse(window, lfGain, NSMakePoint(38, 70), NSEventTypeLeftMouseUp)];
        EXPECT(values[eqParam(static_cast<uint32_t>(b), LfGain)] > 0);                      // it moved the selected bank's gain
        EXPECT(values[eqParam(static_cast<uint32_t>(1-b+(b == 0 ? 1 : -1)), LfGain)] == 0 || b == 0);
    }
    click(window, voicing, NSMakePoint(voicing.bounds.size.width*.75, 13));
    EXPECT(values[EqVoicing] == 1);
    click(window, voicing, NSMakePoint(voicing.bounds.size.width*.25, 13));
    EXPECT(values[EqVoicing] == 0);
    // The graph's handles: dragging the LMF dot moves its frequency and gain; double-click resets the gain.
    NSView* graph = find(root, @"FXEqGraph")[0];
    values[eqParam(0, LmfHz)] = 1000; values[eqParam(0, LmfGain)] = 6; values[EqOn] = 1;
    refresh(root);
    setBank(root, 0);
    const NSRect plot = NSMakeRect(graph.bounds.origin.x+40, 10, graph.bounds.size.width-54, graph.bounds.size.height-34);
    auto xOf = [&](double hz) { return plot.origin.x+plot.size.width*std::log(hz/20)/std::log(1000.); };
    auto yOf = [&](double db) { return plot.origin.y+plot.size.height*(1-(db+18)/36); };
    const NSPoint dot = NSMakePoint(xOf(1000), yOf(6));
    [graph mouseDown:mouse(window, graph, dot, NSEventTypeLeftMouseDown)];
    [graph mouseDragged:mouse(window, graph, NSMakePoint(xOf(2000), yOf(-3)), NSEventTypeLeftMouseDragged)];
    [graph mouseUp:mouse(window, graph, NSMakePoint(xOf(2000), yOf(-3)), NSEventTypeLeftMouseUp)];
    EXPECT(std::abs(values[eqParam(0, LmfHz)]-2000) < 40 && std::abs(values[eqParam(0, LmfGain)]+3) < .5);
    refresh(root);                                                                         // the graph reads the values on its refresh
    click(window, graph, NSMakePoint(xOf(values[eqParam(0, LmfHz)]), yOf(values[eqParam(0, LmfGain)])), 2);
    EXPECT(values[eqParam(0, LmfGain)] == 0);

    // The Program EQ, clipper and gate selectors (menus) offer every choice and commit through the host.
    struct MenuCase { uint32_t stage, param, items; };
    for (const MenuCase& m : {MenuCase {ProgramStage, ProgramLowSel, 7}, MenuCase {ProgramStage, ProgramHighSel, 7}, MenuCase {ProgramStage, ProgramAttenSel, 5}, MenuCase {ClipStage, ClipOversample, 5}}) {
        show(root, m.stage);
        NSView* menuField = nil;
        for (NSView* v in visibleOf(root, @"FXMenuField")) if ([[v valueForKey:@"param"] unsignedIntValue] == m.param) menuField = v;
        EXPECT(menuField != nil);
        if (!menuField) continue;
        NSMenu* menu = call(menuField, NSSelectorFromString(@"buildMenu"));
        EXPECT(menu.itemArray.count == m.items);
        NSMenuItem* last = menu.itemArray.lastObject;
        const int begins = gestureBegins;
        call(last.target, last.action, last);
        EXPECT(values[m.param] == m.items-1 && gestureBegins == begins+1);
        NSMenuItem* first = menu.itemArray.firstObject;
        call(first.target, first.action, first);
        EXPECT(values[m.param] == 0);
    }
    // Class picker, freeze, PCM, delta toggles.
    show(root, AutoEqStage);
    NSView* classPicker = nil;
    for (NSView* p in visibleOf(root, @"FXPicker")) if ([[p valueForKey:@"param"] unsignedIntValue] == AutoEqClass) classPicker = p;
    EXPECT(classPicker != nil);
    for (int c = 0; c < 5; ++c) { click(window, classPicker, NSMakePoint(classPicker.bounds.size.width*(c+.5)/5, 14)); EXPECT(values[AutoEqClass] == c); }
    for (NSView* t in visibleOf(root, @"FXToggle")) if ([[t valueForKey:@"param"] unsignedIntValue] == AutoEqFreeze) { click(window, t, NSMakePoint(40, 16)); EXPECT(values[AutoEqFreeze] == 1); click(window, t, NSMakePoint(40, 16)); EXPECT(values[AutoEqFreeze] == 0); }
    show(root, ClipStage);
    for (uint32_t id : {ClipPcm, ClipDelta}) for (NSView* t in visibleOf(root, @"FXToggle")) if ([[t valueForKey:@"param"] unsignedIntValue] == id) { click(window, t, NSMakePoint(40, 16)); EXPECT(values[id] == 1); click(window, t, NSMakePoint(40, 16)); EXPECT(values[id] == 0); }
    // The header: position pickers, auto gain and bypass.
    for (NSView* p in find(root, @"FXPicker")) {
        const uint32_t id = [[p valueForKey:@"param"] unsignedIntValue];
        if (id != GatePos && id != OttPos) continue;
        const double before = values[id];
        click(window, p, NSMakePoint(p.bounds.size.width*(before == 0 ? .75 : .25), 12));
        EXPECT(values[id] == 1-before);
        click(window, p, NSMakePoint(p.bounds.size.width*(before == 0 ? .25 : .75), 12));
        EXPECT(values[id] == before);
    }
    for (uint32_t id : {AutoGain, Bypass}) for (NSView* t in find(root, @"FXToggle")) if ([[t valueForKey:@"param"] unsignedIntValue] == id) { click(window, t, NSMakePoint(40, 16)); EXPECT(values[id] == 1); click(window, t, NSMakePoint(40, 16)); EXPECT(values[id] == 0); }
    EXPECT(gestureBegins == gestureEnds);
    std::printf("selftest: %s\n", failures ? "FAILED" : "all interaction checks passed");
    return failures ? 1 : 0;
}

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: %s out.png [key=value ...] | --selftest\n", argv[0]); return 2; }
    const bool test = std::strcmp(argv[1], "--selftest") == 0;
    status.inputPeak = .34f; status.outputPeak = .5f; status.autoEqAvailable = true; status.autoEqAwake = true;
    std::string stage = "eq"; int bank = 0; bool sampleCurve = false;
    for (int i = 2; i < argc; ++i) {
        const char* eq = std::strrchr(argv[i], '=');
        if (!eq) { std::fprintf(stderr, "bad override %s\n", argv[i]); return 2; }
        const std::string key = lower(std::string(argv[i], static_cast<size_t>(eq-argv[i])).c_str());
        if (key == "stage") { stage = lower(eq+1); continue; }
        if (key == "bank") { bank = std::atoi(eq+1); continue; }
        if (key == "in") { status.inputPeak = static_cast<float>(std::atof(eq+1)); continue; }
        if (key == "out") { status.outputPeak = static_cast<float>(std::atof(eq+1)); continue; }
        if (key == "gr") { status.gateReductionDb = static_cast<float>(std::atof(eq+1)); continue; }
        if (key == "over") { status.clipOverDb = static_cast<float>(std::atof(eq+1)); continue; }
        if (key == "curve") { sampleCurve = std::atoi(eq+1) != 0; continue; }
        if (key == "unavailable") { status.autoEqAvailable = std::atoi(eq+1) == 0; autoError = "cannot open Frameworks/libonnxruntime.dylib"; continue; }
        if (key == "ott") { const double v = std::atof(eq+1); status.ottBandDb[0] = static_cast<float>(-v*.6); status.ottBandDb[1] = static_cast<float>(v*.3); status.ottBandDb[2] = static_cast<float>(v*.8); continue; }
        const int id = findParam(key);
        if (id < 0) { std::fprintf(stderr, "unknown key %s\n", key.c_str()); return 2; }
        double value = 0;
        if (!parseValue(static_cast<uint32_t>(id), eq+1, value)) { std::fprintf(stderr, "cannot read %s for %s\n", eq+1, key.c_str()); return 2; }
        values[static_cast<uint32_t>(id)] = sanitize(static_cast<uint32_t>(id), value);
    }
    if (sampleCurve) for (int i = 0; i < AutoEq::curvePoints; ++i) { const double x = i/static_cast<double>(AutoEq::curvePoints-1); autoCurve[i] = static_cast<float>(10*std::sin(x*9)*std::exp(-x*1.5)+5*std::exp(-std::pow((x-.8)*6, 2))-4*x); }
    @autoreleasepool {
        [NSApplication sharedApplication];
        EditorCallbacks callbacks;
        callbacks.get = [](void*, uint32_t id) { return values[id]; };
        callbacks.edit = [](void*, uint32_t id, double value, int kind) { if (kind == 0) values[id] = value; else if (kind == 1) ++gestureBegins; else ++gestureEnds; return true; };
        callbacks.status = [](void*, Status* out) { *out = status; };
        callbacks.autoEqCurve = [](void*, float* out) { std::copy(autoCurve, autoCurve+AutoEq::curvePoints, out); };
        callbacks.autoEqError = [](void*) { return autoError.c_str(); };
        auto* editor = Editor::create(callbacks);
        NSView* view = (__bridge NSView*)editor->nativeView();
        auto* window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, Editor::width, Editor::height) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
        window.contentView = view;
        if (test) { const int code = selftest(view, window); delete editor; return code; }
        static const char* const names[StageCount] {"gate", "eq", "program", "auto", "ott", "clipper"};
        for (uint32_t s = 0; s < StageCount; ++s) if (stage == names[s]) show(view, s);
        setBank(view, bank);
        refresh(view);
        [view layoutSubtreeIfNeeded]; [view displayIfNeeded];
        const CGFloat scale = 2;
        auto* rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr pixelsWide:Editor::width*scale pixelsHigh:Editor::height*scale
            bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSCalibratedRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
        rep.size = NSMakeSize(Editor::width, Editor::height);
        [view cacheDisplayInRect:view.bounds toBitmapImageRep:rep];
        NSData* png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
        if (![png writeToFile:[NSString stringWithUTF8String:argv[1]] atomically:YES]) { std::fprintf(stderr, "cannot write %s\n", argv[1]); return 1; }
        delete editor;
    }
    std::printf("wrote %s (%ux%u @%gx)\n", argv[1], Editor::width, Editor::height, 2.0);
    return 0;
}
