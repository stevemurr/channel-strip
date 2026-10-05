#include "Ui.h"
#include "../AutoEq.h"
#include "../Clipper.h"
#include "../Gate.h"
#include "../Ott.h"
#include "../Sections.h"
#include <algorithm>
#include <cmath>

using namespace strip;

namespace {
// The plot area inside a graph's bounds: room on the left for dB labels and below for frequency labels.
struct Plot {
    NSRect r;
    double minF = 20, maxF = 20000, minDb = -18, maxDb = 18;
    CGFloat x(double hz) const { return r.origin.x+r.size.width*static_cast<CGFloat>(std::log(hz/minF)/std::log(maxF/minF)); }
    CGFloat y(double db) const { return r.origin.y+r.size.height*static_cast<CGFloat>(1-(db-minDb)/(maxDb-minDb)); }
    double hz(CGFloat px) const { return minF*std::pow(maxF/minF, (px-r.origin.x)/r.size.width); }
    double db(CGFloat py) const { return minDb+(maxDb-minDb)*(1-(py-r.origin.y)/r.size.height); }
};
NSRect plotRect(NSRect bounds) { return NSMakeRect(bounds.origin.x+40, bounds.origin.y+10, bounds.size.width-54, bounds.size.height-34); }

void drawGrid(const Plot& p, double dbStep, bool frequencyGrid) {
    uiFillPanel(p.r, 4, uiColor(kBackground, .75), nil);
    auto* grid = [NSBezierPath bezierPath];
    for (double d = std::ceil(p.minDb/dbStep)*dbStep; d <= p.maxDb+1e-9; d += dbStep) { [grid moveToPoint:NSMakePoint(p.r.origin.x, p.y(d))]; [grid lineToPoint:NSMakePoint(NSMaxX(p.r), p.y(d))]; }
    if (frequencyGrid)
        for (double f : {30., 40., 50., 60., 70., 80., 90., 100., 200., 300., 400., 500., 600., 700., 800., 900., 1000., 2000., 3000., 4000., 5000., 6000., 7000., 8000., 9000., 10000.}) {
            [grid moveToPoint:NSMakePoint(p.x(f), p.r.origin.y)]; [grid lineToPoint:NSMakePoint(p.x(f), NSMaxY(p.r))];
        }
    grid.lineWidth = .5; [uiColor(kLine, .55) setStroke]; [grid stroke];
    auto* zero = [NSBezierPath bezierPath];
    [zero moveToPoint:NSMakePoint(p.r.origin.x, p.y(0))]; [zero lineToPoint:NSMakePoint(NSMaxX(p.r), p.y(0))];
    zero.lineWidth = 1; [uiColor(kFaint) setStroke]; [zero stroke];
    for (double d = std::ceil(p.minDb/dbStep)*dbStep; d <= p.maxDb+1e-9; d += dbStep)
        uiDrawText([NSString stringWithFormat:@"%+.0f", d], NSMakeRect(p.r.origin.x-34, p.y(d)-6, 28, 12), 8.5, uiColor(kFaint), NSFontWeightMedium, 0, NSTextAlignmentRight);
    if (frequencyGrid)
        for (double f : {100., 1000., 10000.}) {
            NSString* label = f >= 1000 ? [NSString stringWithFormat:@"%.0fk", f/1000] : [NSString stringWithFormat:@"%.0f", f];
            uiDrawText(label, NSMakeRect(p.x(f)-20, NSMaxY(p.r)+4, 40, 12), 8.5, uiColor(kFaint), NSFontWeightMedium, 0, NSTextAlignmentCenter);
        }
}

// A curve as a path over `n` points, given dB at each frequency.
NSBezierPath* curvePath(const Plot& p, const std::vector<double>& freqs, const std::vector<double>& dbs, bool closeToZero) {
    auto* path = [NSBezierPath bezierPath];
    for (size_t i = 0; i < freqs.size(); ++i) {
        const NSPoint pt = NSMakePoint(p.x(freqs[i]), p.y(std::clamp(dbs[i], p.minDb-6, p.maxDb+6)));
        if (i == 0) [path moveToPoint:pt]; else [path lineToPoint:pt];
    }
    if (closeToZero) { [path lineToPoint:NSMakePoint(p.x(freqs.back()), p.y(0))]; [path lineToPoint:NSMakePoint(p.x(freqs.front()), p.y(0))]; [path closePath]; }
    return path;
}
std::vector<double> logFrequencies(int n = 240) {
    std::vector<double> f(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) f[static_cast<size_t>(i)] = 20*std::pow(1000., i/static_cast<double>(n-1));
    return f;
}
// The Auto EQ's published curve, sampled at any frequency.
double autoCurveAt(const float* curve, double hz) {
    const double position = std::clamp(std::log(hz/20.)/std::log(1000.), 0., 1.)*(AutoEq::curvePoints-1);
    const int i = std::min(static_cast<int>(position), AutoEq::curvePoints-2);
    const double f = position-i;
    return curve[i]+(curve[i+1]-curve[i])*f;
}
}

// ---------------------------------------------------------------- base
@implementation FXGraph
- (BOOL)isFlipped { return YES; }
- (void)sync { self.needsDisplay = YES; }
@end

// ---------------------------------------------------------------- EQ response, with draggable bands
@implementation FXEqGraph {
    EqSection eq_;
    ProgramSection program_;
    Values values_;
    float autoCurve_[AutoEq::curvePoints];
    int dragging_;               // -1 none; 0 LF, 1 LMF, 2 HMF, 3 HF, 4 HPF, 5 LPF
    int hover_;
}
- (instancetype)initWithFrame:(NSRect)frame {
    self = [super initWithFrame:frame];
    if (!self) return nil;
    eq_.prepare(48000); program_.prepare(48000);
    values_ = defaults(); dragging_ = hover_ = -1;
    std::fill(autoCurve_, autoCurve_+AutoEq::curvePoints, 0.f);
    [self addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect options:NSTrackingMouseMoved|NSTrackingActiveAlways|NSTrackingInVisibleRect|NSTrackingMouseEnteredAndExited owner:self userInfo:nil]];
    return self;
}
- (void)setBank:(NSInteger)bank { if (_bank != bank) { _bank = bank; self.needsDisplay = YES; } }
- (void)sync {
    values_ = [self.host allValues];
    eq_.set(values_); program_.set(values_);
    [self.host autoEqCurve:autoCurve_];
    self.needsDisplay = YES;
}
- (uint32_t)gainParam:(int)handle { static const EqKey keys[4] {LfGain, LmfGain, HmfGain, HfGain}; return eqParam(static_cast<uint32_t>(_bank), keys[handle]); }
- (uint32_t)freqParam:(int)handle { static const EqKey keys[6] {LfHz, LmfHz, HmfHz, HfHz, HpfHz, LpfHz}; return eqParam(static_cast<uint32_t>(_bank), keys[handle]); }
- (NSPoint)handlePosition:(int)handle {
    Plot p; p.r = plotRect(self.bounds);
    const double hz = values_[[self freqParam:handle]];
    if (handle >= 4) return NSMakePoint(p.x(hz), NSMaxY(p.r)-8);
    return NSMakePoint(p.x(hz), p.y(values_[[self gainParam:handle]]));
}
- (int)handleAt:(NSPoint)point {
    int best = -1; CGFloat bestDistance = 14;
    for (int h = 0; h < 6; ++h) {
        if (h == 4 && values_[eqParam(static_cast<uint32_t>(_bank), HpfOn)] < .5) continue;
        if (h == 5 && values_[eqParam(static_cast<uint32_t>(_bank), LpfOn)] < .5) continue;
        const NSPoint c = [self handlePosition:h];
        const CGFloat d = std::hypot(c.x-point.x, c.y-point.y);
        if (d < bestDistance) { bestDistance = d; best = h; }
    }
    return best;
}
- (void)mouseMoved:(NSEvent*)event {
    const int h = [self handleAt:[self convertPoint:event.locationInWindow fromView:nil]];
    if (h != hover_) { hover_ = h; self.needsDisplay = YES; }
}
- (void)mouseExited:(NSEvent*)event { (void)event; if (hover_ != -1) { hover_ = -1; self.needsDisplay = YES; } }
- (void)mouseDown:(NSEvent*)event {
    const NSPoint point = [self convertPoint:event.locationInWindow fromView:nil];
    const int h = [self handleAt:point];
    if (h < 0) return;
    if (event.clickCount >= 2 && h < 4) { [self.host commit:[self gainParam:h] value:0]; return; }
    dragging_ = h;
    [self.host begin:[self freqParam:h]];
    if (h < 4) [self.host begin:[self gainParam:h]];
}
- (void)mouseDragged:(NSEvent*)event {
    if (dragging_ < 0) return;
    const NSPoint point = [self convertPoint:event.locationInWindow fromView:nil];
    Plot p; p.r = plotRect(self.bounds);
    const uint32_t fp = [self freqParam:dragging_];
    [self.host set:fp value:sanitize(fp, p.hz(std::clamp(point.x, p.r.origin.x, NSMaxX(p.r))))];
    if (dragging_ < 4) { const uint32_t gp = [self gainParam:dragging_]; [self.host set:gp value:sanitize(gp, std::round(p.db(std::clamp(point.y, p.r.origin.y, NSMaxY(p.r)))*10)/10)]; }
}
- (void)mouseUp:(NSEvent*)event {
    (void)event;
    if (dragging_ < 0) return;
    [self.host end:[self freqParam:dragging_]];
    if (dragging_ < 4) [self.host end:[self gainParam:dragging_]];
    dragging_ = -1;
}
// Scrolling over a mid band's handle changes its Q.
- (void)scrollWheel:(NSEvent*)event {
    const int h = [self handleAt:[self convertPoint:event.locationInWindow fromView:nil]];
    if (h != 1 && h != 2) return;
    const uint32_t q = eqParam(static_cast<uint32_t>(_bank), h == 1 ? LmfQ : HmfQ);
    const double delta = event.scrollingDeltaY*(event.hasPreciseScrollingDeltas ? .004 : .03);
    if (delta == 0) return;
    [self.host begin:q]; [self.host set:q value:sanitize(q, values_[q]*std::exp(delta*3))]; [self.host end:q];
}
- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    Plot p; p.r = plotRect(self.bounds);
    uiFillPanel(self.bounds, 12, uiColor(kPanel), uiColor(kLine));
    drawGrid(p, 6, true);
    const auto freqs = logFrequencies();
    const NSColor* tint = uiColor(stageTint(EqStage));
    // Every bank's own curve (the Mid and Side banks act on those components), the selected one bold.
    std::vector<double> total(freqs.size(), 0.);
    const bool eqOn = values_[EqOn] >= .5, progOn = values_[ProgramOn] >= .5, autoOn = values_[AutoEqOn] >= .5;
    for (size_t i = 0; i < freqs.size(); ++i) {
        if (eqOn) total[i] += eq_.magnitudeDb(0, freqs[i]);
        if (progOn) total[i] += program_.magnitudeDb(freqs[i]);
        if (autoOn && values_[AutoEqAmount] > 0) total[i] += autoCurveAt(autoCurve_, freqs[i])*values_[AutoEqAmount]*.01*values_[AutoEqRange]*.01;
    }
    if (progOn || autoOn) {
        auto* line = curvePath(p, freqs, total, false);
        line.lineWidth = 1.6; [uiColor(kText, .9) setStroke]; [line stroke];
    }
    for (uint32_t b = 0; b < bankCount; ++b) {
        if (static_cast<NSInteger>(b) == _bank) continue;
        std::vector<double> d(freqs.size());
        for (size_t i = 0; i < freqs.size(); ++i) d[i] = eq_.magnitudeDb(b, freqs[i]);
        auto* line = curvePath(p, freqs, d, false);
        line.lineWidth = 1; [[tint colorWithAlphaComponent:eqOn ? .35 : .15] setStroke]; [line stroke];
    }
    std::vector<double> sel(freqs.size());
    for (size_t i = 0; i < freqs.size(); ++i) sel[i] = eq_.magnitudeDb(static_cast<uint32_t>(_bank), freqs[i]);
    [NSGraphicsContext saveGraphicsState];
    [NSBezierPath clipRect:p.r];
    auto* fill = curvePath(p, freqs, sel, true);
    [[tint colorWithAlphaComponent:eqOn ? .16 : .06] setFill]; [fill fill];
    auto* line = curvePath(p, freqs, sel, false);
    line.lineWidth = 2.2; [[tint colorWithAlphaComponent:eqOn ? 1 : .45] setStroke]; [line stroke];
    [NSGraphicsContext restoreGraphicsState];
    // The band handles.
    static NSString* const names[6] {@"LF", @"LMF", @"HMF", @"HF", @"HPF", @"LPF"};
    for (int h = 0; h < 6; ++h) {
        if (h == 4 && values_[eqParam(static_cast<uint32_t>(_bank), HpfOn)] < .5) continue;
        if (h == 5 && values_[eqParam(static_cast<uint32_t>(_bank), LpfOn)] < .5) continue;
        const NSPoint c = [self handlePosition:h];
        const BOOL hot = h == hover_ || h == dragging_;
        const CGFloat radius = hot ? 7.5 : 6;
        auto* dot = [NSBezierPath bezierPathWithOvalInRect:NSMakeRect(c.x-radius, c.y-radius, 2*radius, 2*radius)];
        [(h >= 4 ? uiColor(kDim) : tint) setFill]; [dot fill];
        [uiColor(kBackground) setStroke]; dot.lineWidth = 1.5; [dot stroke];
        uiDrawText(names[h], NSMakeRect(c.x-16, c.y-(h >= 4 ? 22 : 21), 32, 11), 8, hot ? uiColor(kText) : uiColor(kDim), NSFontWeightBold, .6, NSTextAlignmentCenter);
    }
    NSString* legend = [NSString stringWithFormat:@"%s BANK   ·   drag a band: frequency and gain · scroll over LMF/HMF: Q · double-click: reset gain", bankNames[static_cast<size_t>(_bank)]];
    uiDrawText(legend.uppercaseString, NSMakeRect(p.r.origin.x+8, p.r.origin.y+6, 600, 11), 8, uiColor(kFaint), NSFontWeightBold, .8, NSTextAlignmentLeft);
    if (progOn || autoOn) uiDrawText(@"— TOTAL: STEREO + PROGRAM + AUTO", NSMakeRect(NSMaxX(p.r)-260, p.r.origin.y+6, 252, 11), 8, uiColor(kDim), NSFontWeightBold, .8, NSTextAlignmentRight);
}
@end

// ---------------------------------------------------------------- program EQ curve
@implementation FXProgramGraph {
    ProgramSection program_;
    Values values_;
}
- (instancetype)initWithFrame:(NSRect)frame { self = [super initWithFrame:frame]; if (self) { program_.prepare(48000); values_ = defaults(); } return self; }
- (void)sync { values_ = [self.host allValues]; program_.set(values_); self.needsDisplay = YES; }
- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    Plot p; p.r = plotRect(self.bounds); p.minDb = -15; p.maxDb = 15;
    uiFillPanel(self.bounds, 12, uiColor(kPanel), uiColor(kLine));
    drawGrid(p, 5, true);
    const auto freqs = logFrequencies();
    std::vector<double> d(freqs.size());
    for (size_t i = 0; i < freqs.size(); ++i) d[i] = program_.magnitudeDb(freqs[i]);
    NSColor* tint = uiColor(stageTint(ProgramStage));
    const BOOL on = values_[ProgramOn] >= .5;
    [NSGraphicsContext saveGraphicsState];
    [NSBezierPath clipRect:p.r];
    [[tint colorWithAlphaComponent:on ? .16 : .06] setFill]; [curvePath(p, freqs, d, true) fill];
    auto* line = curvePath(p, freqs, d, false);
    line.lineWidth = 2.2; [[tint colorWithAlphaComponent:on ? 1 : .45] setStroke]; [line stroke];
    [NSGraphicsContext restoreGraphicsState];
}
@end

// ---------------------------------------------------------------- auto EQ curve
@implementation FXAutoEqGraph {
    float curve_[AutoEq::curvePoints];
    Values values_;
    Status status_;
}
- (instancetype)initWithFrame:(NSRect)frame { self = [super initWithFrame:frame]; if (self) { values_ = defaults(); std::fill(curve_, curve_+AutoEq::curvePoints, 0.f); } return self; }
- (void)sync { values_ = [self.host allValues]; status_ = [self.host status]; [self.host autoEqCurve:curve_]; self.needsDisplay = YES; }
- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    Plot p; p.r = plotRect(self.bounds); p.minDb = -18; p.maxDb = 18;
    uiFillPanel(self.bounds, 12, uiColor(kPanel), uiColor(kLine));
    drawGrid(p, 6, true);
    std::vector<double> freqs(AutoEq::curvePoints), d(AutoEq::curvePoints);
    const double scale = values_[AutoEqAmount]*.01*values_[AutoEqRange]*.01;
    for (int i = 0; i < AutoEq::curvePoints; ++i) { freqs[static_cast<size_t>(i)] = AutoEq::curveHz(i); d[static_cast<size_t>(i)] = curve_[i]*scale; }
    NSColor* tint = uiColor(stageTint(AutoEqStage));
    const BOOL live = status_.autoEqAvailable && values_[AutoEqOn] >= .5;
    [NSGraphicsContext saveGraphicsState];
    [NSBezierPath clipRect:p.r];
    // Above the line the curve is a boost, below a cut: tinted differently, as in Axon.
    [NSGraphicsContext saveGraphicsState];
    [NSBezierPath clipRect:NSMakeRect(p.r.origin.x, p.r.origin.y, p.r.size.width, p.y(0)-p.r.origin.y)];
    [[tint colorWithAlphaComponent:live ? .28 : .1] setFill]; [curvePath(p, freqs, d, true) fill];
    [NSGraphicsContext restoreGraphicsState];
    [NSGraphicsContext saveGraphicsState];
    [NSBezierPath clipRect:NSMakeRect(p.r.origin.x, p.y(0), p.r.size.width, NSMaxY(p.r)-p.y(0))];
    [[uiColor(0xFF6B5E) colorWithAlphaComponent:live ? .28 : .1] setFill]; [curvePath(p, freqs, d, true) fill];
    [NSGraphicsContext restoreGraphicsState];
    auto* line = curvePath(p, freqs, d, false);
    line.lineWidth = 2; [[tint colorWithAlphaComponent:live ? 1 : .4] setStroke]; [line stroke];
    [NSGraphicsContext restoreGraphicsState];
    NSString* note = !status_.autoEqAvailable ? @"AUTO EQ UNAVAILABLE" : (values_[AutoEqOn] < .5 ? @"AUTO EQ IS OFF" : (values_[AutoEqFreeze] >= .5 ? @"FROZEN: HOLDING THE LAST CURVE" : @"LISTENING: THE CURVE FOLLOWS THE PROGRAM"));
    uiDrawText(note, NSMakeRect(p.r.origin.x+8, p.r.origin.y+6, 520, 11), 8, status_.autoEqAvailable ? uiColor(kFaint) : uiColor(kRed), NSFontWeightBold, .8, NSTextAlignmentLeft);
}
@end

// ---------------------------------------------------------------- gate transfer curve
@implementation FXGateGraph { Values values_; Status status_; }
- (instancetype)initWithFrame:(NSRect)frame { self = [super initWithFrame:frame]; if (self) values_ = defaults(); return self; }
- (void)sync { values_ = [self.host allValues]; status_ = [self.host status]; self.needsDisplay = YES; }
- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    Plot p; p.r = NSMakeRect(NSMinX(self.bounds)+40, 10, self.bounds.size.width-54, self.bounds.size.height-34); p.minF = 1; p.maxF = 2; p.minDb = -80; p.maxDb = 0;
    uiFillPanel(self.bounds, 12, uiColor(kPanel), uiColor(kLine));
    drawGrid(p, 20, false);
    // x is the input level in dB: borrow Plot::y for both axes.
    const auto level = [&](double db) { return p.r.origin.x+p.r.size.width*static_cast<CGFloat>((db+80)/80); };
    for (double d = -60; d <= 0; d += 20) uiDrawText([NSString stringWithFormat:@"%.0f", d], NSMakeRect(level(d)-20, NSMaxY(p.r)+4, 40, 12), 8.5, uiColor(kFaint), NSFontWeightMedium, 0, NSTextAlignmentCenter);
    const double threshold = values_[GateThreshold], range = values_[GateRange], hysteresis = values_[GateHysteresis];
    NSColor* tint = uiColor(stageTint(GateStage));
    // The hysteresis band: where it stays open once open.
    uiFillRect(NSMakeRect(level(threshold-hysteresis), p.r.origin.y, level(threshold)-level(threshold-hysteresis), p.r.size.height), [tint colorWithAlphaComponent:.12]);
    auto* unity = [NSBezierPath bezierPath];
    [unity moveToPoint:NSMakePoint(level(-80), p.y(-80))]; [unity lineToPoint:NSMakePoint(level(0), p.y(0))];
    unity.lineWidth = 1; [uiColor(kFaint) setStroke]; [unity stroke];
    const BOOL on = values_[GateOn] >= .5;
    auto* curve = [NSBezierPath bezierPath];
    [curve moveToPoint:NSMakePoint(level(-80), p.y(std::max(-80., -80-range)))];
    [curve lineToPoint:NSMakePoint(level(threshold), p.y(std::max(-80., threshold-range)))];
    [curve lineToPoint:NSMakePoint(level(threshold), p.y(threshold))];
    [curve lineToPoint:NSMakePoint(level(0), p.y(0))];
    curve.lineWidth = 2.2; [[tint colorWithAlphaComponent:on ? 1 : .45] setStroke]; [curve stroke];
    uiDrawText(@"INPUT LEVEL (dB) →   OUTPUT LEVEL (dB) ↑", NSMakeRect(p.r.origin.x+8, p.r.origin.y+6, 400, 11), 8, uiColor(kFaint), NSFontWeightBold, .8, NSTextAlignmentLeft);
}
@end

// ---------------------------------------------------------------- OTT static curves
@implementation FXOttGraph { Values values_; Status status_; Ott ott_; }
- (instancetype)initWithFrame:(NSRect)frame { self = [super initWithFrame:frame]; if (self) { values_ = defaults(); ott_.prepare(48000); } return self; }
- (void)sync { values_ = [self.host allValues]; status_ = [self.host status]; ott_.set(ottSettings(values_)); self.needsDisplay = YES; }
- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    Plot p; p.r = NSMakeRect(40, 10, self.bounds.size.width-54, self.bounds.size.height-34); p.minF = 1; p.maxF = 2; p.minDb = -24; p.maxDb = 36;
    uiFillPanel(self.bounds, 12, uiColor(kPanel), uiColor(kLine));
    drawGrid(p, 12, false);
    const auto level = [&](double db) { return p.r.origin.x+p.r.size.width*static_cast<CGFloat>((db+80)/80); };
    for (double d = -60; d <= 0; d += 20) uiDrawText([NSString stringWithFormat:@"%.0f", d], NSMakeRect(level(d)-20, NSMaxY(p.r)+4, 40, 12), 8.5, uiColor(kFaint), NSFontWeightMedium, 0, NSTextAlignmentCenter);
    const BOOL on = values_[OttOn] >= .5;
    static const unsigned bandTints[3] {0xFF8A7A, 0xF0C96B, 0x7CC4E8};
    [NSGraphicsContext saveGraphicsState];
    [NSBezierPath clipRect:p.r];
    for (int b = 0; b < 3; ++b) {
        auto* curve = [NSBezierPath bezierPath];
        for (double l = -80; l <= 0; l += 1) {
            const NSPoint pt = NSMakePoint(level(l), p.y(ott_.staticGainDb(l, b)+values_[OttLow+static_cast<uint32_t>(b)]));
            if (l == -80) [curve moveToPoint:pt]; else [curve lineToPoint:pt];
        }
        curve.lineWidth = 2; [[uiColor(bandTints[b]) colorWithAlphaComponent:on ? .95 : .4] setStroke]; [curve stroke];
    }
    [NSGraphicsContext restoreGraphicsState];
    uiDrawText(@"BAND LEVEL (dB) →   GAIN (dB) ↑     LOW · MID · HIGH", NSMakeRect(p.r.origin.x+8, p.r.origin.y+6, 420, 11), 8, uiColor(kFaint), NSFontWeightBold, .8, NSTextAlignmentLeft);
}
@end

// ---------------------------------------------------------------- clipper transfer curve
@implementation FXClipGraph { Values values_; Status status_; }
- (instancetype)initWithFrame:(NSRect)frame { self = [super initWithFrame:frame]; if (self) values_ = defaults(); return self; }
- (void)sync { values_ = [self.host allValues]; status_ = [self.host status]; self.needsDisplay = YES; }
- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    const CGFloat side = std::min(self.bounds.size.width-54, self.bounds.size.height-34);
    NSRect r = NSMakeRect(40+(self.bounds.size.width-54-side)/2, 10, side, side);
    uiFillPanel(self.bounds, 12, uiColor(kPanel), uiColor(kLine));
    uiFillPanel(r, 4, uiColor(kBackground, .75), nil);
    const double extent = 1.25;
    const auto X = [&](double v) { return r.origin.x+r.size.width*static_cast<CGFloat>((v+extent)/(2*extent)); };
    const auto Y = [&](double v) { return r.origin.y+r.size.height*static_cast<CGFloat>(1-(v+extent)/(2*extent)); };
    auto* grid = [NSBezierPath bezierPath];
    for (double v : {-1., -.5, 0., .5, 1.}) { [grid moveToPoint:NSMakePoint(X(v), r.origin.y)]; [grid lineToPoint:NSMakePoint(X(v), NSMaxY(r))]; [grid moveToPoint:NSMakePoint(r.origin.x, Y(v))]; [grid lineToPoint:NSMakePoint(NSMaxX(r), Y(v))]; }
    grid.lineWidth = .5; [uiColor(kLine, .6) setStroke]; [grid stroke];
    auto* unity = [NSBezierPath bezierPath];
    [unity moveToPoint:NSMakePoint(X(-extent), Y(-extent))]; [unity lineToPoint:NSMakePoint(X(extent), Y(extent))];
    unity.lineWidth = 1; [uiColor(kFaint) setStroke]; [unity stroke];
    const ClipperSettings s = clipperSettings(values_);
    const double T = dbToGain(s.thresholdDb), tilt = s.tilt*9;
    const BOOL on = values_[ClipOn] >= .5;
    NSColor* tint = uiColor(stageTint(ClipStage));
    [NSGraphicsContext saveGraphicsState];
    [NSBezierPath clipRect:r];
    if (s.blend > 0) {
        static const unsigned bandTints[3] {0xFF8A7A, 0xF0C96B, 0x7CC4E8};
        for (int b = 0; b < 3; ++b) {
            const double bt = T*dbToGain(b == 0 ? tilt : b == 2 ? -tilt : 0);
            auto* c = [NSBezierPath bezierPath];
            for (double x = -extent; x <= extent+1e-9; x += .01) { const NSPoint pt = NSMakePoint(X(x), Y(Clipper::curve(x, bt, s.knee))); if (x == -extent) [c moveToPoint:pt]; else [c lineToPoint:pt]; }
            c.lineWidth = 1.2; [[uiColor(bandTints[b]) colorWithAlphaComponent:.6*s.blend+.15] setStroke]; [c stroke];
        }
    }
    auto* curve = [NSBezierPath bezierPath];
    for (double x = -extent; x <= extent+1e-9; x += .01) { const NSPoint pt = NSMakePoint(X(x), Y(Clipper::curve(x, T, s.knee))); if (x == -extent) [curve moveToPoint:pt]; else [curve lineToPoint:pt]; }
    curve.lineWidth = 2.4; [[tint colorWithAlphaComponent:on ? 1 : .45] setStroke]; [curve stroke];
    [NSGraphicsContext restoreGraphicsState];
    uiDrawText(@"INPUT →   OUTPUT ↑", NSMakeRect(r.origin.x+8, r.origin.y+6, 260, 11), 8, uiColor(kFaint), NSFontWeightBold, .8, NSTextAlignmentLeft);
    if (status_.clipOverDb > .05) uiDrawText([NSString stringWithFormat:@"CLIPPING %.1f dB OVER", status_.clipOverDb], NSMakeRect(r.origin.x+8, NSMaxY(r)-18, 260, 11), 8.5, tint, NSFontWeightBold, .8, NSTextAlignmentLeft);
}
@end
