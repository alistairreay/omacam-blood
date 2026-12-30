/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * libcamera for omacam, by a C ABI. libcamera has only C++ to offer; this library
 * keeps its objects and leaves every decision to the program (src/camera.blood).
 *
 * All functions but omc_error_text are for one thread. libcamera's own thread only
 * leaves its news in a list and rings `bell`, an eventfd; omc_take hands them out.
 *
 * Numbers are 32-bit words, floats by their bits, so that nothing depends on the
 * machine. A value of a control, a property or the metadata is a slot of OMC_SLOT
 * words: how many words follow, and the words. Controls to set are a list of
 * operations: key, count, words.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OMC_ABI 1
#define OMC_SLOT 10

/* The keys of controls, in this order, and of their ranges in omc_camera. */
enum omc_control {
	OMC_AE_ENABLE, OMC_AE_METERING_MODE, OMC_EXPOSURE_VALUE, OMC_EXPOSURE_TIME,
	OMC_EXPOSURE_TIME_MODE, OMC_ANALOGUE_GAIN, OMC_ANALOGUE_GAIN_MODE, OMC_AWB_ENABLE,
	OMC_AWB_MODE, OMC_COLOUR_GAINS, OMC_COLOUR_TEMPERATURE, OMC_FRAME_DURATION_LIMITS,
	OMC_AF_MODE, OMC_AF_METERING, OMC_AF_WINDOWS, OMC_AF_TRIGGER, OMC_AF_PAUSE,
	OMC_LENS_POSITION, OMC_CONTROLS
};

/* The keys of the metadata. */
enum omc_meta {
	OMC_META_TIMESTAMP, OMC_META_EXPOSURE_TIME, OMC_META_ANALOGUE_GAIN, OMC_META_DIGITAL_GAIN,
	OMC_META_COLOUR_GAINS, OMC_META_AF_STATE, OMC_META_LENS_POSITION, OMC_META_AE_STATE,
	OMC_META_BLACK_LEVELS, OMC_META_COLOUR_MATRIX, OMC_META_SATURATION, OMC_META_CONTRAST,
	OMC_META_SHARPNESS, OMC_META_GAMMA, OMC_METAS
};

/* What went wrong, by the step. */
enum omc_step {
	OMC_OK, OMC_FIND, OMC_ACQUIRE, OMC_GENERATE, OMC_CONFIGURE, OMC_STREAM, OMC_RAW_STREAM,
	OMC_ALLOCATE, OMC_ALLOCATE_RAW, OMC_MAP, OMC_CREATE_REQUEST, OMC_ADD_BUFFER,
	OMC_ADD_RAW_BUFFER, OMC_START
};

/* omc_camera: slots for location, rotation, the largest crop and the active area, then for each
 * control four words: 0 when the camera hasn't got it, 1 without a range in numbers, 2 with whole
 * numbers, 3 with floats; the least; the most; unused. */
#define OMC_CAMERA_WORDS (4 * OMC_SLOT + 4 * OMC_CONTROLS)
/* omc_configure, asked: width and height (0: the library's choice), buffers, whether to add a raw
 * stream, whether the processor reads the frames. */
#define OMC_WANT_WORDS 5
/* omc_configure, got: errno, status (0 valid, 1 adjusted, 2 invalid), DRM fourcc, whether it has
 * a modifier, width, height, stride, bytes of a frame, buffers; the raw stream's Bayer order
 * (RGGB, GRBG, GBRG, BGGR from 0; -1 for any other format), width, height, stride. */
#define OMC_GOT_WORDS 13
/* omc_run, got: errno, buffers, requests that couldn't be queued, and the range of
 * FrameDurationLimits as in omc_camera. */
#define OMC_RUN_WORDS 7
/* omc_take, a frame: the request, whether it completed, whether the picture and the raw picture
 * are good, the sequence number, three unused, then a slot for each of the metadata. */
#define OMC_FRAME_WORDS (8 + OMC_METAS * OMC_SLOT)

struct omc;

int32_t omc_abi(void);
/* Starts libcamera. NULL and an errno when it doesn't. */
struct omc *omc_open(int32_t bell, int32_t *error);
void omc_close(struct omc *o);
/* strerror. */
void omc_error_text(int32_t code, char *text, int32_t size);

/* Looks which cameras there are; how many. */
int32_t omc_cameras(struct omc *o);
/* `text` gets the id and the sensor's model, each with its NUL. */
void omc_camera(struct omc *o, int32_t index, int32_t *words, char *text, int32_t size);

/* Takes the camera and proposes a configuration, which `text` then describes. May be called again
 * with another wish. Answers a step. */
int32_t omc_configure(struct omc *o, const char *id, const int32_t *want, int32_t *got, char *text, int32_t size);
/* Applies the configuration and starts the stream. Answers a step. */
int32_t omc_run(struct omc *o, const int32_t *controls, int32_t count, int32_t *got);
/* Stops the stream, if any, and lets go of the camera and its memory. An errno. */
int32_t omc_stop(struct omc *o);

/* The next news: 0 none, 1 a frame, 2 a camera came, 3 a camera went (`text` has its id). */
int32_t omc_take(struct omc *o, int32_t *words, char *text, int32_t size);
/* A request's picture (or its raw one) in memory; `words` gets the dmabuf, offset and length. */
void *omc_buffer(struct omc *o, int32_t request, int32_t raw, int32_t *words);
/* Gives a request back to the camera, with controls for it. An errno. */
int32_t omc_requeue(struct omc *o, int32_t request, const int32_t *controls, int32_t count);

#ifdef __cplusplus
}
#endif
