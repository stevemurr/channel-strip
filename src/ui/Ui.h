// Shared pieces of the editor: the palette, text drawing, the host protocol every control talks to, and the widgets.
#pragma once
#import <AppKit/AppKit.h>
#include "../Chain.h"
#include "../Parameters.h"

// ---------------------------------------------------------------- palette & text
NSColor* uiColor(unsigned rgb, CGFloat alpha = 1);
extern const unsigned kBackground, kPanel, kPanelHi, kLine, kTrack, kText, kDim, kFaint, kRed;
unsigned stageTint(uint32_t stage);
void uiDrawText(NSString* string, NSRect rect, CGFloat size, NSColor* tint, NSFontWeight weight, CGFloat kern, NSTextAlignment alignment);
void uiFillPanel(NSRect r, CGFloat radius, NSColor* fill, NSColor* stroke);
// NSRectFill copies its color over what is there, ignoring alpha; this blends.
void uiFillRect(NSRect r, NSColor* color);

// ---------------------------------------------------------------- host protocol
@protocol FXHost <NSObject>
- (double)valueFor:(uint32_t)pid;
- (void)begin:(uint32_t)pid;
- (void)set:(uint32_t)pid value:(double)value;
- (void)end:(uint32_t)pid;
- (void)commit:(uint32_t)pid value:(double)value;           // begin + set + end
- (NSString*)textFor:(uint32_t)pid value:(double)value;
- (BOOL)parse:(NSString*)text for:(uint32_t)pid into:(double*)value;
- (strip::Status)status;
- (void)autoEqCurve:(float*)out;                              // strip::AutoEq::curvePoints values in dB
- (NSString*)autoEqError;
- (strip::Values)allValues;                                   // every parameter now, for the graphs
@end

// ---------------------------------------------------------------- widgets
// A plain container whose coordinates run from the top, like the rest of the editor's layout.
@interface FXFlipped : NSView
@end

@interface FXKnob : NSView <NSTextFieldDelegate>
@property (weak) id<FXHost> host;
@property (nonatomic) uint32_t param;
@property (nonatomic) NSString* title;
@property (nonatomic) NSColor* tint;
@property (nonatomic) BOOL compact;
@property (nonatomic) NSString* detail;
- (void)sync;
@end

@interface FXToggle : NSView
@property (weak) id<FXHost> host;
@property (nonatomic) uint32_t param;
@property NSString* title;
@property (nonatomic) NSColor* tint;
@property BOOL big;
@property (nonatomic) BOOL on;
- (void)sync;
@end

@interface FXPicker : NSView
@property (weak) id<FXHost> host;
@property (nonatomic) uint32_t param;
@property (nonatomic) NSArray<NSString*>* titles;
@property (nonatomic) NSColor* tint;
@property (nonatomic) NSInteger selected;
@property NSString* spoken;
@property (copy) void (^onChange)(NSInteger);       // for a picker that is not a parameter (a bank, say)
- (void)sync;
@end

@interface FXMenuField : NSView
@property (weak) id<FXHost> host;
@property (nonatomic) uint32_t param;
@property (nonatomic) NSArray<NSString*>* titles;
@property (nonatomic) NSColor* tint;
@property (nonatomic) NSString* label;
@property (nonatomic) NSInteger selected;
@property NSString* spoken;
- (NSMenu*)buildMenu;
- (void)sync;
@end

// A level bar: horizontal or vertical, 0..1, with an optional peak mark and a zero line for bipolar (gain) readouts.
@interface FXMeter : NSView
@property (nonatomic) float value;           // 0..1 (unipolar) or -1..1 (bipolar)
@property (nonatomic) BOOL vertical, bipolar;
@property (nonatomic) NSColor* tint;
@end

// ---------------------------------------------------------------- graphs (src/ui/Graphs.mm)
@interface FXGraph : NSView
@property (weak) id<FXHost> host;
- (void)sync;
@end
// The EQ response, with draggable bands: drawn for the selected bank, the others faint, and the total of the strip's EQs.
@interface FXEqGraph : FXGraph
@property (nonatomic) NSInteger bank;
@end
@interface FXProgramGraph : FXGraph
@end
@interface FXAutoEqGraph : FXGraph
@end
@interface FXGateGraph : FXGraph
@end
@interface FXOttGraph : FXGraph
@end
@interface FXClipGraph : FXGraph
@end
