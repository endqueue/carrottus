#ifndef CRGPU_TEST_METAL_OBJECTS_H
#define CRGPU_TEST_METAL_OBJECTS_H

/* What a Metal object of Carrottus GPU holds of Metal's, read through the
 * backend's own record (crgpu_test_metal_objects.m), Metal builds of
 * crgpu_objects_test only. */

#include <crgpu.h>

/* Destroys [sampler] and returns how many references to its
 * MTLSamplerState are left after the destroy, this call's own left out: 0
 * once the destroy released all the sampler held (card S138). */
unsigned long crgpu_test_metal_sampler_destroy_references(crgpu_sampler sampler);

#endif
