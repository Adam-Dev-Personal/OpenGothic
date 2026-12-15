// The CMake glob for Objective-C++ sources is not filtered by OPENGOTHIC_DEBUG_INTERFACE, so this file guards itself.
#if defined(OPENGOTHIC_DEBUG_INTERFACE)

#include "headlessactivity.h"

#if __has_feature(objc_arc)
#error "Objective C++ ARC is not supported"
#endif

#import <Foundation/Foundation.h>

void HeadlessActivity::begin() {
  static id<NSObject> activity = nil;
  if(activity != nil)
    return;
  @autoreleasepool {
    // NSActivityIdleSystemSleepDisabled is left out on purpose: the system may still sleep, only throttling is off.
    const NSActivityOptions opt = NSActivityUserInitiatedAllowingIdleSystemSleep | NSActivityLatencyCritical;
    activity = [[[NSProcessInfo processInfo] beginActivityWithOptions:opt reason:@"OpenGothic -headless-tick"] retain];
    }
  }

#endif
