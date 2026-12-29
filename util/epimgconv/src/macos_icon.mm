#import <Cocoa/Cocoa.h>

void epimgconvSetMacOSDockIcon(const unsigned char *data, unsigned int length)
{
  @autoreleasepool {
    NSString *path = [[NSBundle mainBundle] pathForResource:@"epimgconv"
                                                       ofType:@"icns"];
    NSImage *icon = path ? [[NSImage alloc] initWithContentsOfFile:path] : nil;
    if (!icon) {
      NSData *bytes = [NSData dataWithBytes:data length:length];
      icon = [[NSImage alloc] initWithData:bytes];
    }
    if (icon) {
      [[NSApplication sharedApplication] setApplicationIconImage:icon];
      [icon release];
    }
  }
}
