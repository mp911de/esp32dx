#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <Vision/Vision.h>

enum { SCALE = 2 };

static CGImageRef picture(const char* path, const CGRect* area) {
	NSData* data = [NSData dataWithContentsOfFile:@(path)];
	int width = 0;
	int height = 0;
	int start = 0;
	if (!data || sscanf(data.bytes, "P6 %d %d 255%n", &width, &height, &start) != 2 || !start ||
		data.length != (size_t)start + 1 + (size_t)width * height * 3) {
		return NULL;
	}
	NSData* pixels = [data subdataWithRange:NSMakeRange(start + 1, (size_t)width * height * 3)];
	CGColorSpaceRef colours = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGDataProviderRef provider = CGDataProviderCreateWithCFData((__bridge CFDataRef)pixels);
	CGImageRef image = CGImageCreate(width, height, 8, 24, (size_t)width * 3, colours,
		(CGBitmapInfo)kCGImageAlphaNone, provider, NULL, false, kCGRenderingIntentDefault);
	if (image && area) {
		CGImageRef part = CGImageCreateWithImageInRect(image, *area);
		CGImageRelease(image);
		image = part;
	}
	size_t columns = CGImageGetWidth(image) * SCALE;
	size_t rows = CGImageGetHeight(image) * SCALE;
	CGContextRef context = CGBitmapContextCreate(NULL, columns, rows, 8, 0,
		colours, (CGBitmapInfo)kCGImageAlphaNoneSkipLast);
	CGContextSetInterpolationQuality(context, kCGInterpolationNone);
	CGContextDrawImage(context, CGRectMake(0, 0, columns, rows), image);
	CGImageRef scaled = CGBitmapContextCreateImage(context);
	CGContextRelease(context);
	CGImageRelease(image);
	CGDataProviderRelease(provider);
	CGColorSpaceRelease(colours);
	return scaled;
}

int main(int argc, char** argv) {
	@autoreleasepool {
		if (argc != 2 && argc != 6) {
			fprintf(stderr, "Usage: read-text PICTURE.ppm [X Y WIDTH HEIGHT]\n");
			return 2;
		}
		CGRect area = CGRectZero;
		if (argc == 6) {
			area = CGRectMake(atoi(argv[2]), atoi(argv[3]), atoi(argv[4]), atoi(argv[5]));
		}
		CGImageRef image = picture(argv[1], argc == 6 ? &area : NULL);
		if (!image) {
			fprintf(stderr, "%s is not a binary PPM\n", argv[1]);
			return 1;
		}
		VNRecognizeTextRequest* request = [VNRecognizeTextRequest new];
		request.recognitionLevel = VNRequestTextRecognitionLevelAccurate;
		request.usesLanguageCorrection = NO;
		request.automaticallyDetectsLanguage = NO;
		request.recognitionLanguages = @[ @"en-US", @"de-DE" ];
		NSError* error = nil;
		VNImageRequestHandler* handler = [[VNImageRequestHandler alloc] initWithCGImage:image options:@{}];
		BOOL done = [handler performRequests:@[ request ] error:&error];
		CGImageRelease(image);
		if (!done) {
			fprintf(stderr, "%s\n", error.localizedDescription.UTF8String);
			return 1;
		}
		for (VNRecognizedTextObservation* line in request.results) {
			printf("%s\n", [line topCandidates:1].firstObject.string.UTF8String);
		}
	}
	return 0;
}
