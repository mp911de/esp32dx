#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <stdlib.h>

#include "internal.h"

static const float QUALITY = 0.95F;

ServiceJpeg service_port_jpeg(const uint16_t* rgb565, int width, int height,
							  uint8_t** jpeg, size_t* length, size_t* needed) {
	const size_t pixels = (size_t)width * (size_t)height;
	uint8_t* rgbx = malloc(pixels * 4);
	if (rgbx == NULL) {
		*needed = pixels * 4;
		return SERVICE_JPEG_NO_MEMORY;
	}
	for (size_t index = 0; index < pixels; index++) {
		const uint16_t pixel = rgb565[index];
		rgbx[index * 4] = (uint8_t)(((pixel >> 11) * 255 + 15) / 31);
		rgbx[index * 4 + 1] = (uint8_t)((((pixel >> 5) & 63) * 255 + 31) / 63);
		rgbx[index * 4 + 2] = (uint8_t)(((pixel & 31) * 255 + 15) / 31);
		rgbx[index * 4 + 3] = 255;
	}
	CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGDataProviderRef provider =
		CGDataProviderCreateWithData(NULL, rgbx, pixels * 4, NULL);
	CGImageRef image =
		CGImageCreate((size_t)width, (size_t)height, 8, 32, (size_t)width * 4,
					  space, (CGBitmapInfo)kCGImageAlphaNoneSkipLast, provider,
					  NULL, false, kCGRenderingIntentDefault);
	CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
	CGImageDestinationRef destination =
		CGImageDestinationCreateWithData(data, CFSTR("public.jpeg"), 1, NULL);
	CFNumberRef quality = CFNumberCreate(NULL, kCFNumberFloatType, &QUALITY);
	const void* keys[] = {kCGImageDestinationLossyCompressionQuality};
	const void* values[] = {quality};
	CFDictionaryRef options = CFDictionaryCreate(
		NULL, keys, values, 1, &kCFTypeDictionaryKeyCallBacks,
		&kCFTypeDictionaryValueCallBacks);
	ServiceJpeg encoded = SERVICE_JPEG_FAILED;
	if (image != NULL && destination != NULL) {
		CGImageDestinationAddImage(destination, image, options);
		encoded = CGImageDestinationFinalize(destination) ? SERVICE_JPEG_DONE
														  : SERVICE_JPEG_FAILED;
	}
	if (encoded == SERVICE_JPEG_DONE) {
		*length = (size_t)CFDataGetLength(data);
		*jpeg = malloc(*length);
		if (*jpeg == NULL) {
			*needed = *length;
			encoded = SERVICE_JPEG_NO_MEMORY;
		} else {
			CFDataGetBytes(data, CFRangeMake(0, (CFIndex)*length), *jpeg);
		}
	}
	CFRelease(options);
	CFRelease(quality);
	if (destination != NULL) {
		CFRelease(destination);
	}
	CFRelease(data);
	CGImageRelease(image);
	CGDataProviderRelease(provider);
	CGColorSpaceRelease(space);
	free(rgbx);
	return encoded;
}

void service_port_jpeg_free(uint8_t* jpeg) { free(jpeg); }
