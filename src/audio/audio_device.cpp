#include "audio/audio_device.hpp"

// Only the sound card part of miniaudio is needed
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

#include <algorithm>

// --- Ring buffer: one thread writes, another one reads ---

static std::size_t write_buffer(ma_pcm_rb& buffer, const float* samples, std::size_t count) {
    std::size_t done = 0;

    // Two parts when the free space goes around the end of the buffer
    while (done < count) {
        ma_uint32 part = static_cast<ma_uint32>(count - done);
        void* space = nullptr;
        if (ma_pcm_rb_acquire_write(&buffer, &part, &space) != MA_SUCCESS || part == 0) break;

        std::copy(samples + done, samples + done + part, static_cast<float*>(space));
        ma_pcm_rb_commit_write(&buffer, part);
        done += part;
    }

    return done;
}

static std::size_t read_buffer(ma_pcm_rb& buffer, float* samples, std::size_t count) {
    std::size_t done = 0;

    while (done < count) {
        ma_uint32 part = static_cast<ma_uint32>(count - done);
        void* data = nullptr;
        if (ma_pcm_rb_acquire_read(&buffer, &part, &data) != MA_SUCCESS || part == 0) break;

        const float* source = static_cast<const float*>(data);
        std::copy(source, source + part, samples + done);
        ma_pcm_rb_commit_read(&buffer, part);
        done += part;
    }

    return done;
}

// --- Sound card ---

// One direction: microphone or speaker
struct Stream {
    ma_device device;
    ma_pcm_rb buffer;
    bool open = false;

    std::vector<std::string> names;
    std::vector<ma_device_id> ids;
};

// Called by the audio thread. If the buffer is full, the new samples are lost
static void on_input(ma_device* device, void*, const void* input, ma_uint32 count) {
    write_buffer(static_cast<Stream*>(device->pUserData)->buffer, static_cast<const float*>(input), count);
}

// Called by the audio thread. The output is already filled with silence
static void on_output(ma_device* device, void* output, const void*, ma_uint32 count) {
    read_buffer(static_cast<Stream*>(device->pUserData)->buffer, static_cast<float*>(output), count);
}

struct AudioDevice::Implementation {
    ma_context context;
    bool ready = false;
    Stream input;
    Stream output;

    explicit Implementation(bool silent) {
        const ma_backend fake = ma_backend_null;
        ma_context_config config = ma_context_config_init();
        config.pulse.pApplicationName = "RTTV";

        if (ma_context_init(silent ? &fake : nullptr, silent ? 1 : 0, &config, &context) != MA_SUCCESS) return;

        // miniaudio uses its fake sound card when it finds nothing else: that is an error here
        if (!silent && context.backend == ma_backend_null) {
            ma_context_uninit(&context);
            return;
        }
        ready = true;
    }

    ~Implementation() {
        stop(input);
        stop(output);
        if (ready) ma_context_uninit(&context);
    }

    std::expected<void, std::string> start(Stream& stream, bool is_input, int index) {
        stop(stream);

        if (!ready) return std::unexpected("No sound system found");
        if (index != DEFAULT && (index < 0 || static_cast<std::size_t>(index) >= stream.ids.size())) {
            return std::unexpected("This audio device does not exist");
        }

        ma_device_config config = ma_device_config_init(is_input ? ma_device_type_capture : ma_device_type_playback);
        ma_device_id* id = index == DEFAULT ? nullptr : &stream.ids[static_cast<std::size_t>(index)];
        config.capture.format = ma_format_f32;
        config.capture.channels = 1;
        config.capture.pDeviceID = is_input ? id : nullptr;
        config.playback.format = ma_format_f32;
        config.playback.channels = 1;
        config.playback.pDeviceID = is_input ? nullptr : id;
        config.sampleRate = SAMPLE_RATE;
        config.dataCallback = is_input ? on_input : on_output;
        config.pUserData = &stream;

        if (ma_pcm_rb_init(ma_format_f32, 1, SAMPLE_RATE, nullptr, nullptr, &stream.buffer) != MA_SUCCESS) {
            return std::unexpected("Not enough memory for the audio buffer");
        }

        ma_result result = ma_device_init(&context, &config, &stream.device);
        if (result != MA_SUCCESS) {
            ma_pcm_rb_uninit(&stream.buffer);
            return std::unexpected(std::string("Cannot open the audio device: ") + ma_result_description(result));
        }
        stream.open = true;

        result = ma_device_start(&stream.device);
        if (result != MA_SUCCESS) {
            stop(stream);
            return std::unexpected(std::string("Cannot start the audio device: ") + ma_result_description(result));
        }

        return {};
    }

    void stop(Stream& stream) {
        if (!stream.open) return;
        ma_device_uninit(&stream.device); // waits for the audio thread
        ma_pcm_rb_uninit(&stream.buffer);
        stream.open = false;
    }

    // Also false when the device was unplugged
    static bool running(const Stream& stream) {
        return stream.open && ma_device_is_started(&stream.device);
    }
};

// --- Public functions ---

AudioDevice::AudioDevice(bool silent) : impl(std::make_unique<Implementation>(silent)) {
    refresh();
}

AudioDevice::~AudioDevice() = default;

void AudioDevice::refresh() {
    ma_device_info* outputs = nullptr;
    ma_device_info* inputs = nullptr;
    ma_uint32 output_count = 0;
    ma_uint32 input_count = 0;

    if (!impl->ready || ma_context_get_devices(&impl->context, &outputs, &output_count, &inputs, &input_count) != MA_SUCCESS) {
        output_count = 0;
        input_count = 0;
    }

    auto fill = [](Stream& stream, const ma_device_info* devices, ma_uint32 count) {
        stream.names.clear();
        stream.ids.clear();
        for (ma_uint32 i = 0; i < count; i++) {
            stream.names.push_back(devices[i].name);
            stream.ids.push_back(devices[i].id);
        }
    };
    fill(impl->input, inputs, input_count);
    fill(impl->output, outputs, output_count);
}

const std::vector<std::string>& AudioDevice::input_names() const { return impl->input.names; }
const std::vector<std::string>& AudioDevice::output_names() const { return impl->output.names; }

std::expected<void, std::string> AudioDevice::start_input(int device) { return impl->start(impl->input, true, device); }
std::expected<void, std::string> AudioDevice::start_output(int device) { return impl->start(impl->output, false, device); }

void AudioDevice::stop_input() { impl->stop(impl->input); }
void AudioDevice::stop_output() { impl->stop(impl->output); }

bool AudioDevice::input_running() const { return Implementation::running(impl->input); }
bool AudioDevice::output_running() const { return Implementation::running(impl->output); }

std::vector<float> AudioDevice::read() {
    if (!impl->input.open) return {};

    std::vector<float> samples(ma_pcm_rb_available_read(&impl->input.buffer));
    samples.resize(read_buffer(impl->input.buffer, samples.data(), samples.size()));
    return samples;
}

std::size_t AudioDevice::write(const std::vector<float>& samples) {
    if (!impl->output.open) return 0;
    return write_buffer(impl->output.buffer, samples.data(), samples.size());
}

std::size_t AudioDevice::queued() const {
    return impl->output.open ? ma_pcm_rb_available_read(&impl->output.buffer) : 0;
}
