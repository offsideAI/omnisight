#include "platform/win/win_narrator.h"

#include <windows.h>

#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if defined(_GAMING_XBOX)

// ---- Xbox: XSpeechSynthesizer + XAudio2 -------------------------------------------------
// Not yet compiled against the GDK (see PLAN.md, "What has not been verified").
#include <XSpeechSynthesizer.h>
#include <xaudio2.h>

namespace omni {

namespace {

class XboxNarrator final : public INarrator {
 public:
  XboxNarrator() { worker_ = std::thread([this] { run(); }); }

  ~XboxNarrator() override {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopping_ = true;
    }
    wake_.notify_all();
    worker_.join();
  }

  void speak(const std::string& text, bool interrupt) override {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (interrupt) {
        queue_.clear();
        ++generation_;  // tells the worker to cut off what is playing
      }
      queue_.push_back(text);
    }
    wake_.notify_one();
  }

  void stop() override {
    std::lock_guard<std::mutex> lock(mutex_);
    queue_.clear();
    ++generation_;
  }

 private:
  /** Find the PCM format and samples inside the RIFF/WAVE stream the synthesizer returns. */
  static bool parseWave(const std::vector<uint8_t>& wave, WAVEFORMATEX* format, const uint8_t** data, uint32_t* dataBytes) {
    if (wave.size() < 12 || std::memcmp(wave.data(), "RIFF", 4) != 0 || std::memcmp(wave.data() + 8, "WAVE", 4) != 0) return false;
    bool haveFormat = false;
    size_t at = 12;
    while (at + 8 <= wave.size()) {
      uint32_t size = 0;
      std::memcpy(&size, wave.data() + at + 4, 4);
      const size_t body = at + 8;
      if (body + size > wave.size()) break;
      if (std::memcmp(wave.data() + at, "fmt ", 4) == 0 && size >= 16) {
        std::memset(format, 0, sizeof(*format));
        std::memcpy(format, wave.data() + body, 16);
        haveFormat = true;
      } else if (std::memcmp(wave.data() + at, "data", 4) == 0) {
        *data = wave.data() + body;
        *dataBytes = size;
        return haveFormat;
      }
      at = body + size + (size & 1);
    }
    return false;
  }

  void run() {
    Microsoft::WRL::ComPtr<IXAudio2> audio;
    IXAudio2MasteringVoice* master = nullptr;
    XSpeechSynthesizerHandle synthesizer = nullptr;
    if (FAILED(XAudio2Create(audio.GetAddressOf())) || FAILED(audio->CreateMasteringVoice(&master)) ||
        FAILED(XSpeechSynthesizerCreate(&synthesizer))) {
      return;  // no narration on this console; the app carries on without it
    }
    for (;;) {
      std::string text;
      uint64_t generation = 0;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        wake_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
        if (stopping_) break;
        text = std::move(queue_.front());
        queue_.pop_front();
        generation = generation_;
      }
      XSpeechSynthesizerStreamHandle stream = nullptr;
      if (FAILED(XSpeechSynthesizerCreateStreamFromText(synthesizer, text.c_str(), &stream))) continue;
      size_t size = 0;
      std::vector<uint8_t> wave;
      if (SUCCEEDED(XSpeechSynthesizerGetStreamDataSize(stream, &size)) && size > 0) {
        wave.resize(size);
        size_t used = 0;
        if (FAILED(XSpeechSynthesizerGetStreamData(stream, wave.size(), wave.data(), &used))) wave.clear();
        else wave.resize(used);
      }
      XSpeechSynthesizerCloseStreamHandle(stream);

      WAVEFORMATEX format{};
      const uint8_t* data = nullptr;
      uint32_t dataBytes = 0;
      if (!parseWave(wave, &format, &data, &dataBytes)) continue;
      IXAudio2SourceVoice* voice = nullptr;
      if (FAILED(audio->CreateSourceVoice(&voice, &format))) continue;
      XAUDIO2_BUFFER buffer{};
      buffer.AudioBytes = dataBytes;
      buffer.pAudioData = data;
      buffer.Flags = XAUDIO2_END_OF_STREAM;
      if (SUCCEEDED(voice->SubmitSourceBuffer(&buffer)) && SUCCEEDED(voice->Start())) {
        // Play to the end unless a newer, interrupting line arrives.
        for (;;) {
          XAUDIO2_VOICE_STATE state{};
          voice->GetState(&state);
          if (state.BuffersQueued == 0) break;
          {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_ || generation_ != generation) break;
          }
          Sleep(15);
        }
      }
      voice->DestroyVoice();
    }
    XSpeechSynthesizerCloseHandle(synthesizer);
    if (master) master->DestroyVoice();
  }

  std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<std::string> queue_;
  uint64_t generation_ = 0;
  bool stopping_ = false;
  std::thread worker_;
};

}  // namespace

std::unique_ptr<INarrator> createNarrator() {
  return std::make_unique<XboxNarrator>();
}

}  // namespace omni

#else

// ---- Windows desktop: SAPI --------------------------------------------------------------
#include <sapi.h>

namespace omni {

namespace {

class SapiNarrator final : public INarrator {
 public:
  explicit SapiNarrator(ISpVoice* voice) : voice_(voice) {}
  ~SapiNarrator() override { voice_->Release(); }

  void speak(const std::string& text, bool interrupt) override {
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(static_cast<size_t>(length), L'\0');
    if (length > 0) MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), &wide[0], length);
    // Asynchronous, so the frame never waits for speech; plain text, so nothing in a place name is read as markup.
    DWORD flags = SPF_ASYNC | SPF_IS_NOT_XML;
    if (interrupt) flags |= SPF_PURGEBEFORESPEAK;
    voice_->Speak(wide.c_str(), flags, nullptr);
  }

  void stop() override { voice_->Speak(L"", SPF_ASYNC | SPF_PURGEBEFORESPEAK, nullptr); }

 private:
  ISpVoice* voice_;
};

}  // namespace

std::unique_ptr<INarrator> createNarrator() {
  ISpVoice* voice = nullptr;
  if (FAILED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice, reinterpret_cast<void**>(&voice))) || !voice) return nullptr;
  return std::make_unique<SapiNarrator>(voice);
}

}  // namespace omni

#endif
