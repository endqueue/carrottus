/*
 * crgpu_test_metal_objects - see crgpu_test_metal_objects.h.
 */

#import <Metal/Metal.h>

#include "../src/gpu/backends/metal/crgpumetal.h"
#include "crgpu_test_metal_objects.h"

unsigned long crgpu_test_metal_sampler_destroy_references(crgpu_sampler sampler) {
	id<MTLSamplerState> state = [((crgpu_sampler_metal *)sampler)->_sampler_state_mtl retain];
	crgpu_sampler_destroy(sampler);
	const unsigned long left = (unsigned long)[state retainCount] - 1;
	[state release];
	return left;
}
