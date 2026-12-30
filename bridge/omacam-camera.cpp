/* SPDX-License-Identifier: GPL-3.0-or-later */
/* See omacam-camera.h. */

#include "omacam-camera.h"

#include <errno.h>
#include <string.h>

#include <algorithm>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <libcamera/libcamera.h>

using namespace libcamera;

/* 0.8 has the standard library's in place of its own. */
#if LIBCAMERA_VERSION_MAJOR > 0 || LIBCAMERA_VERSION_MINOR >= 8
#include <span>
template<typename T, size_t N = std::dynamic_extent>
using Span = std::span<T, N>;
#endif

#define API extern "C" __attribute__((visibility("default")))

static const ControlId *const control_ids[OMC_CONTROLS] = {
	&controls::AeEnable, &controls::AeMeteringMode, &controls::ExposureValue, &controls::ExposureTime,
	&controls::ExposureTimeMode, &controls::AnalogueGain, &controls::AnalogueGainMode, &controls::AwbEnable,
	&controls::AwbMode, &controls::ColourGains, &controls::ColourTemperature, &controls::FrameDurationLimits,
	&controls::AfMode, &controls::AfMetering, &controls::AfWindows, &controls::AfTrigger, &controls::AfPause,
	&controls::LensPosition,
};

static const ControlId *const meta_ids[OMC_METAS] = {
	&controls::SensorTimestamp, &controls::ExposureTime, &controls::AnalogueGain, &controls::DigitalGain,
	&controls::ColourGains, &controls::AfState, &controls::LensPosition, &controls::AeState,
	&controls::SensorBlackLevels, &controls::ColourCorrectionMatrix, &controls::Saturation, &controls::Contrast,
	&controls::Sharpness, &controls::Gamma,
};

struct Mapping {
	void *at;
	size_t length;
};

struct omc {
	int bell;
	std::unique_ptr<CameraManager> manager;
	std::vector<std::shared_ptr<Camera>> cameras;

	std::shared_ptr<Camera> camera;
	std::unique_ptr<CameraConfiguration> config;
	std::unique_ptr<FrameBufferAllocator> allocator;
	std::vector<std::unique_ptr<Request>> requests;
	std::vector<Mapping> maps;
	Stream *streams[2] = {};
	bool read = false;

	/* What libcamera's thread leaves here. */
	std::mutex lock;
	std::vector<Request *> done;
	std::vector<std::pair<int32_t, std::string>> changes;

	void ring()
	{
		uint64_t one = 1;
		ssize_t n = write(bell, &one, sizeof(one));
		(void)n;
	}
	void completed(Request *request)
	{
		{
			std::lock_guard<std::mutex> l(lock);
			done.push_back(request);
		}
		ring();
	}
	void changed(int32_t kind, const std::shared_ptr<Camera> &c)
	{
		{
			std::lock_guard<std::mutex> l(lock);
			changes.emplace_back(kind, c->id());
		}
		ring();
	}
	void added(std::shared_ptr<Camera> c) { changed(2, c); }
	void removed(std::shared_ptr<Camera> c) { changed(3, c); }
};

static void say(char *text, int32_t size, const std::string &s)
{
	size_t n = std::min<size_t>(s.size(), size - 1);
	memcpy(text, s.data(), n);
	text[n] = 0;
}

/* The words of a value; none for text, or when there is no such value. */
static void slot(const ControlList &list, unsigned int id, int32_t *out)
{
	out[0] = 0;
	if (!list.contains(id))
		return;
	const ControlValue &v = list.get(id);
	Span<const uint8_t> d = v.data();
	size_t n = 0;
	switch (v.type()) {
	case ControlTypeBool:
	case ControlTypeByte:
		for (; n < d.size() && n < OMC_SLOT - 1; n++)
			out[1 + n] = d[n];
		break;
	case ControlTypeInteger32:
	case ControlTypeUnsigned32:
	case ControlTypeInteger64:
	case ControlTypeFloat:
	case ControlTypeRectangle:
	case ControlTypeSize:
	case ControlTypePoint:
		n = std::min<size_t>(d.size() / 4, OMC_SLOT - 1);
		memcpy(out + 1, d.data(), n * 4);
		break;
	default:
		break;
	}
	out[0] = n;
}

/* A bound as a whole number or a float; false for anything else. */
static bool bound(const ControlValue &v, int32_t *out)
{
	const uint8_t *d = v.data().data();
	if (!v.numElements())
		return false;
	int64_t wide;
	switch (v.type()) {
	case ControlTypeInteger32:
	case ControlTypeUnsigned32:
	case ControlTypeFloat:
		memcpy(out, d, 4);
		return true;
	case ControlTypeInteger64:
		memcpy(&wide, d, 8);
		*out = std::clamp<int64_t>(wide, INT32_MIN, INT32_MAX);
		return true;
	default:
		return false;
	}
}

static void range(const ControlInfoMap &map, const ControlId *id, int32_t *out)
{
	out[0] = 0;
	auto it = map.find(id->id());
	if (it == map.end())
		return;
	const ControlInfo &info = it->second;
	bool numbers = bound(info.min(), out + 1) && bound(info.max(), out + 2);
	out[0] = !numbers ? 1 : info.min().type() == ControlTypeFloat ? 3 : 2;
}

/* What the camera hasn't got is left out. */
static void set(ControlList &list, const ControlInfoMap &map, const int32_t *op, int32_t count)
{
	for (const int32_t *end = op + count; op + 2 <= end; op += 2 + op[1]) {
		const ControlId *id = control_ids[op[0]];
		if (!map.count(id->id()))
			continue;
		const int32_t *w = op + 2;
		ControlValue v;
		switch (id->type()) {
		case ControlTypeBool:
			v.set(w[0] != 0);
			break;
		case ControlTypeInteger32:
			v.set(w[0]);
			break;
		case ControlTypeInteger64: {
			int64_t both[2] = { w[0], w[1] };
			v.set(Span<const int64_t>(both, 2));
			break;
		}
		case ControlTypeFloat: {
			float f[2] = {};
			memcpy(f, w, op[1] * 4);
			if (op[1] == 2)
				v.set(Span<const float>(f, 2));
			else
				v.set(f[0]);
			break;
		}
		case ControlTypeRectangle: {
			Rectangle r(w[0], w[1], w[2], w[3]);
			v.set(Span<const Rectangle>(&r, 1));
			break;
		}
		default:
			continue;
		}
		list.set(id->id(), v);
	}
}

API int32_t omc_abi(void)
{
	return OMC_ABI;
}

API omc *omc_open(int32_t bell, int32_t *error)
{
	omc *o = new omc;
	o->bell = bell;
	o->manager = std::make_unique<CameraManager>();
	int ret = o->manager->start();
	*error = -ret;
	if (ret) {
		delete o;
		return nullptr;
	}
	/* Only now: the cameras of the start are in omc_cameras(). */
	o->manager->cameraAdded.connect(o, &omc::added);
	o->manager->cameraRemoved.connect(o, &omc::removed);
	return o;
}

API void omc_close(omc *o)
{
	omc_stop(o);
	o->cameras.clear();
	o->manager->stop();
	delete o;
}

API void omc_error_text(int32_t code, char *text, int32_t size)
{
	say(text, size, strerror(code));
}

API int32_t omc_cameras(omc *o)
{
	o->cameras = o->manager->cameras();
	return o->cameras.size();
}

API void omc_camera(omc *o, int32_t index, int32_t *words, char *text, int32_t size)
{
	const Camera &c = *o->cameras[index];
	const ControlList &p = c.properties();
	slot(p, properties::LOCATION, words);
	slot(p, properties::ROTATION, words + OMC_SLOT);
	slot(p, properties::SCALER_CROP_MAXIMUM, words + 2 * OMC_SLOT);
	slot(p, properties::PIXEL_ARRAY_ACTIVE_AREAS, words + 3 * OMC_SLOT);
	for (int i = 0; i < OMC_CONTROLS; i++)
		range(c.controls(), control_ids[i], words + 4 * OMC_SLOT + 4 * i);
	say(text, size, c.id());
	int32_t at = strlen(text) + 1;
	auto model = p.get(properties::Model);
	if (at < size)
		say(text + at, size - at, model ? std::string(*model) : std::string());
}

API int32_t omc_configure(omc *o, const char *id, const int32_t *want, int32_t *got, char *text, int32_t size)
{
	memset(got, 0, OMC_GOT_WORDS * 4);
	if (!o->camera) {
		std::shared_ptr<Camera> c = o->manager->get(id);
		if (!c)
			return OMC_FIND;
		if (int ret = c->acquire()) {
			got[0] = -ret;
			return OMC_ACQUIRE;
		}
		o->camera = std::move(c);
	}
	o->read = want[4];

	std::vector<StreamRole> roles{ StreamRole::Viewfinder };
	if (want[3])
		roles.push_back(StreamRole::Raw);
	o->config = o->camera->generateConfiguration(roles);
	if (!o->config || o->config->size() < roles.size())
		return OMC_GENERATE;
	for (size_t i = 0; i < roles.size(); i++) {
		StreamConfiguration &c = o->config->at(i);
		if (i == 0)
			c.pixelFormat = formats::XRGB8888;
		if (want[0])
			c.size = Size(want[0], want[1]);
		c.bufferCount = want[2];
	}

	got[1] = o->config->validate();
	std::string all;
	for (const StreamConfiguration &c : *o->config)
		all += (all.empty() ? "" : " ") + c.toString();
	say(text, size, all);

	const StreamConfiguration &c = o->config->at(0);
	got[2] = c.pixelFormat.fourcc();
	got[3] = c.pixelFormat.modifier() != 0;
	got[4] = c.size.width;
	got[5] = c.size.height;
	got[6] = c.stride;
	got[7] = c.frameSize;
	got[8] = c.bufferCount;
	got[9] = -1;
	if (o->config->size() > 1) {
		const StreamConfiguration &r = o->config->at(1);
		const PixelFormat orders[] = { formats::SRGGB10_CSI2P, formats::SGRBG10_CSI2P,
					       formats::SGBRG10_CSI2P, formats::SBGGR10_CSI2P };
		for (int i = 0; i < 4; i++)
			if (r.pixelFormat == orders[i])
				got[9] = i;
		got[10] = r.size.width;
		got[11] = r.size.height;
		got[12] = r.stride;
	}
	return OMC_OK;
}

API int32_t omc_run(omc *o, const int32_t *controls, int32_t count, int32_t *got)
{
	memset(got, 0, OMC_RUN_WORDS * 4);
	auto failed = [&](int32_t step, int ret) {
		got[0] = -ret;
		return step;
	};
	Camera *camera = o->camera.get();
	int ret = camera->configure(o->config.get());
	if (ret)
		return failed(OMC_CONFIGURE, ret);
	range(camera->controls(), &controls::FrameDurationLimits, got + 3);

	size_t streams = o->config->size(), n = SIZE_MAX;
	o->allocator = std::make_unique<FrameBufferAllocator>(o->camera);
	for (size_t s = 0; s < streams; s++) {
		o->streams[s] = o->config->at(s).stream();
		if (!o->streams[s])
			return failed(s ? OMC_RAW_STREAM : OMC_STREAM, 0);
		ret = o->allocator->allocate(o->streams[s]);
		if (ret < 0)
			return failed(s ? OMC_ALLOCATE_RAW : OMC_ALLOCATE, ret);
		n = std::min(n, o->allocator->buffers(o->streams[s]).size());
	}
	got[1] = n;

	for (size_t i = 0; i < n; i++) {
		std::unique_ptr<Request> r = camera->createRequest(i);
		if (!r)
			return failed(OMC_CREATE_REQUEST, 0);
		for (size_t s = 0; s < streams; s++) {
			FrameBuffer *b = o->allocator->buffers(o->streams[s])[i].get();
			/* One picture is one plane in the formats asked for. */
			const FrameBuffer::Plane p = b->planes()[0];
			size_t length = p.offset + p.length;
			void *at = mmap(nullptr, length, PROT_READ, MAP_SHARED, p.fd.get(), 0);
			if (at == MAP_FAILED)
				return failed(OMC_MAP, -errno);
			o->maps.push_back({ at, length });
			ret = r->addBuffer(o->streams[s], b);
			if (ret)
				return failed(s ? OMC_ADD_RAW_BUFFER : OMC_ADD_BUFFER, ret);
		}
		o->requests.push_back(std::move(r));
	}

	camera->requestCompleted.connect(o, &omc::completed);
	ControlList list(camera->controls());
	set(list, camera->controls(), controls, count);
	ret = camera->start(&list);
	if (ret)
		return failed(OMC_START, ret);
	for (auto &r : o->requests)
		if (camera->queueRequest(r.get()))
			got[2]++;
	return OMC_OK;
}

API int32_t omc_stop(omc *o)
{
	if (!o->camera)
		return 0;
	int ret = o->camera->stop();
	/* Everything queued has come back as cancelled. */
	o->camera->requestCompleted.disconnect(o);
	{
		std::lock_guard<std::mutex> l(o->lock);
		o->done.clear();
	}
	o->requests.clear();
	for (const Mapping &m : o->maps)
		munmap(m.at, m.length);
	o->maps.clear();
	o->allocator.reset();
	o->config.reset();
	o->streams[0] = o->streams[1] = nullptr;
	o->camera->release();
	o->camera.reset();
	return -ret;
}

static FrameBuffer *buffer(omc *o, int32_t request, int32_t raw)
{
	return o->streams[raw] ? o->requests[request]->findBuffer(o->streams[raw]) : nullptr;
}

/* The processor's caches, where a dmabuf needs that said; anything else refuses, which is fine. */
static void sync(omc *o, int32_t request, uint64_t when)
{
	if (!o->read)
		return;
	for (int s = 0; s < 2; s++)
		if (FrameBuffer *b = buffer(o, request, s)) {
			struct dma_buf_sync how = { when | DMA_BUF_SYNC_READ };
			ioctl(b->planes()[0].fd.get(), DMA_BUF_IOCTL_SYNC, &how);
		}
}

API int32_t omc_take(omc *o, int32_t *words, char *text, int32_t size)
{
	Request *r = nullptr;
	{
		std::lock_guard<std::mutex> l(o->lock);
		if (!o->changes.empty()) {
			auto [kind, id] = std::move(o->changes.front());
			o->changes.erase(o->changes.begin());
			say(text, size, id);
			return kind;
		}
		if (o->done.empty())
			return 0;
		r = o->done.front();
		o->done.erase(o->done.begin());
	}
	int32_t index = r->cookie();
	words[0] = index;
	words[1] = r->status() == Request::RequestComplete;
	for (int s = 0; s < 2; s++) {
		FrameBuffer *b = buffer(o, index, s);
		words[2 + s] = b && b->metadata().status == FrameMetadata::FrameSuccess;
	}
	words[4] = r->sequence();
	const ControlList &metadata = r->metadata();
	for (int i = 0; i < OMC_METAS; i++)
		slot(metadata, meta_ids[i]->id(), words + 8 + i * OMC_SLOT);
	sync(o, index, DMA_BUF_SYNC_START);
	return 1;
}

API void *omc_buffer(omc *o, int32_t request, int32_t raw, int32_t *words)
{
	FrameBuffer *b = buffer(o, request, raw);
	if (!b)
		return nullptr;
	const FrameBuffer::Plane p = b->planes()[0];
	words[0] = p.fd.get();
	words[1] = p.offset;
	words[2] = p.length;
	size_t streams = o->streams[1] ? 2 : 1;
	return static_cast<char *>(o->maps[request * streams + raw].at) + p.offset;
}

API int32_t omc_requeue(omc *o, int32_t request, const int32_t *controls, int32_t count)
{
	sync(o, request, DMA_BUF_SYNC_END);
	Request *r = o->requests[request].get();
	r->reuse(Request::ReuseBuffers);
	set(r->controls(), o->camera->controls(), controls, count);
	return -o->camera->queueRequest(r);
}
