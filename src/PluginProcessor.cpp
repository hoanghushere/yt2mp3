#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

namespace
{

constexpr const char* kStateXmlTag = "YT2MP3State";
constexpr const char* kAttrPreviewGain = "previewGain";
constexpr const char* kAttrLastUrl = "lastSourceUrl";
constexpr const char* kAttrCacheDir = "cacheDirectory";
constexpr const char* kAttrYtdlpPath = "ytdlpPath";
constexpr const char* kAttrFfmpegPath = "ffmpegPath";
constexpr const char* kAttrLastVideoId = "lastVideoId";
constexpr const char* kAttrLastMp3Path = "lastMp3Path";

struct ScopedAudioReaderGuard
{
    std::atomic<int>& target;
    explicit ScopedAudioReaderGuard(std::atomic<int>& slotRef) noexcept : target(slotRef) {}
    ~ScopedAudioReaderGuard() noexcept { target.store(-1, std::memory_order_release); }
};

} // namespace

//==============================================================================
// AuditionEngine::RingSlot
//==============================================================================
YT2MP3AudioProcessor::AuditionEngine::RingSlot::RingSlot()
    : posSeconds(static_cast<std::size_t>(kRingCapacity), 0.0)
{
    audio.clear();
}

//==============================================================================
// AuditionEngine
//==============================================================================
YT2MP3AudioProcessor::AuditionEngine::AuditionEngine()
{
    formatManager.registerBasicFormats();
    readAheadThread.addTimeSliceClient(this);
    readAheadThread.startThread(juce::Thread::Priority::normal);
}

YT2MP3AudioProcessor::AuditionEngine::~AuditionEngine()
{
    shutdown();
}

void YT2MP3AudioProcessor::AuditionEngine::shutdown()
{
    auditionPlaying.store(false, std::memory_order_release);
    readAheadThread.removeTimeSliceClient(this);
    readAheadThread.stopThread(2000);

    std::lock_guard<std::mutex> lock(controlMutex);
    resamplerSource.reset();
    readerSource.reset();
    audioLoaded.store(false, std::memory_order_release);
}

void YT2MP3AudioProcessor::AuditionEngine::prepare(double sampleRate, int maxBlockSize)
{
    juce::ignoreUnused(maxBlockSize);

    std::lock_guard<std::mutex> lock(controlMutex);
    const double safeRate = (sampleRate > 0.0) ? sampleRate : 44100.0;
    const bool rateChanged = std::abs(safeRate - hostSampleRate) > 0.1;
    hostSampleRate = safeRate;

    if (readerSource != nullptr && rateChanged)
    {
        const double currentSec = playheadSeconds.load(std::memory_order_relaxed);
        rebuildResamplerLocked(currentSec);
        resetAndPrefillRingLocked(currentSec);
        readAheadThread.notify();
    }
}

void YT2MP3AudioProcessor::AuditionEngine::release()
{
    auditionPlaying.store(false, std::memory_order_release);
}

bool YT2MP3AudioProcessor::AuditionEngine::loadFile(const juce::String& filePath)
{
    const juce::File file(filePath);
    if (!file.existsAsFile())
        return false;

    std::unique_ptr<juce::AudioFormatReader> reader(formatManager.createReaderFor(file));
    if (reader == nullptr || reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0)
        return false;

    auditionPlaying.store(false, std::memory_order_release);
    playbackEnded.store(false, std::memory_order_release);

    {
        std::lock_guard<std::mutex> lock(controlMutex);
        readerSampleRate = reader->sampleRate;
        totalReaderSamples = reader->lengthInSamples;
        const double durSec = static_cast<double>(totalReaderSamples) / readerSampleRate;

        resamplerSource.reset();
        readerSource = std::make_unique<juce::AudioFormatReaderSource>(reader.release(), true);
        currentFilePath = filePath;

        durationSeconds.store(durSec, std::memory_order_release);
        playheadSeconds.store(0.0, std::memory_order_release);

        rebuildResamplerLocked(0.0);
        resetAndPrefillRingLocked(0.0);
        audioLoaded.store(true, std::memory_order_release);
    }

    readAheadThread.notify();
    return true;
}

void YT2MP3AudioProcessor::AuditionEngine::clearFile()
{
    auditionPlaying.store(false, std::memory_order_release);
    playbackEnded.store(false, std::memory_order_release);
    audioLoaded.store(false, std::memory_order_release);

    std::lock_guard<std::mutex> lock(controlMutex);
    resamplerSource.reset();
    readerSource.reset();
    currentFilePath.clear();
    totalReaderSamples = 0;
    currentHostSamplePos = 0;
    sourceAtEof = true;
    durationSeconds.store(0.0, std::memory_order_release);
    playheadSeconds.store(0.0, std::memory_order_release);

    const int nextIdx = findFreeRingIndexLocked();
    rings[static_cast<std::size_t>(nextIdx)].fifo.reset();
    rings[static_cast<std::size_t>(nextIdx)].eofReached.store(true, std::memory_order_relaxed);
    activeRingIdx.store(nextIdx, std::memory_order_seq_cst);
}

bool YT2MP3AudioProcessor::AuditionEngine::releaseIfFileMatches(const juce::String& filePath,
                                                                 bool& outWasPlaying,
                                                                 double& outPosSeconds)
{
    outWasPlaying = false;
    outPosSeconds = 0.0;

    if (filePath.isEmpty())
        return false;

    std::lock_guard<std::mutex> lock(controlMutex);
    if (currentFilePath.isEmpty() || juce::File(currentFilePath) != juce::File(filePath))
        return false;

    outWasPlaying = auditionPlaying.load(std::memory_order_acquire);
    outPosSeconds = playheadSeconds.load(std::memory_order_relaxed);

    auditionPlaying.store(false, std::memory_order_release);
    playbackEnded.store(false, std::memory_order_release);
    audioLoaded.store(false, std::memory_order_release);

    resamplerSource.reset();
    readerSource.reset();
    currentFilePath.clear();
    totalReaderSamples = 0;
    currentHostSamplePos = 0;
    sourceAtEof = true;
    durationSeconds.store(0.0, std::memory_order_release);
    playheadSeconds.store(0.0, std::memory_order_release);

    const int nextIdx = findFreeRingIndexLocked();
    rings[static_cast<std::size_t>(nextIdx)].fifo.reset();
    rings[static_cast<std::size_t>(nextIdx)].eofReached.store(true, std::memory_order_relaxed);
    activeRingIdx.store(nextIdx, std::memory_order_seq_cst);
    return true;
}

void YT2MP3AudioProcessor::AuditionEngine::play()
{
    if (!audioLoaded.load(std::memory_order_acquire))
        return;

    const double dur = durationSeconds.load(std::memory_order_relaxed);
    const double pos = playheadSeconds.load(std::memory_order_relaxed);
    if (playbackEnded.exchange(false, std::memory_order_acq_rel) || (dur > 0.0 && pos >= dur - 0.01))
        seekToSeconds(0.0);

    auditionPlaying.store(true, std::memory_order_release);
    readAheadThread.notify();
}

void YT2MP3AudioProcessor::AuditionEngine::pause()
{
    auditionPlaying.store(false, std::memory_order_release);
}

void YT2MP3AudioProcessor::AuditionEngine::stop()
{
    auditionPlaying.store(false, std::memory_order_release);
    playbackEnded.store(false, std::memory_order_release);
    seekToSeconds(0.0);
}

void YT2MP3AudioProcessor::AuditionEngine::seekToSeconds(double seconds)
{
    if (!audioLoaded.load(std::memory_order_acquire))
        return;

    {
        std::lock_guard<std::mutex> lock(controlMutex);
        if (readerSource == nullptr || resamplerSource == nullptr)
            return;

        const double dur = durationSeconds.load(std::memory_order_relaxed);
        const double clamped = std::clamp(seconds, 0.0, std::max(0.0, dur));
        playbackEnded.store(false, std::memory_order_release);
        playheadSeconds.store(clamped, std::memory_order_release);

        const auto targetReaderSample = static_cast<juce::int64>(std::llround(clamped * readerSampleRate));
        readerSource->setNextReadPosition(std::clamp<juce::int64>(targetReaderSample, 0, totalReaderSamples));
        resamplerSource->flushBuffers();
        resetAndPrefillRingLocked(clamped);
    }

    readAheadThread.notify();
}

int YT2MP3AudioProcessor::AuditionEngine::findFreeRingIndexLocked() const noexcept
{
    const int currentActive = activeRingIdx.load(std::memory_order_relaxed);
    const int currentReading = audioThreadReadingIdx.load(std::memory_order_seq_cst);
    for (int i = 0; i < kNumRings; ++i)
    {
        if (i != currentActive && i != currentReading)
            return i;
    }
    return (currentActive + 1) % kNumRings;
}

void YT2MP3AudioProcessor::AuditionEngine::rebuildResamplerLocked(double targetSeconds)
{
    if (readerSource == nullptr)
        return;

    const auto targetReaderSample = static_cast<juce::int64>(std::llround(std::max(0.0, targetSeconds) * readerSampleRate));
    readerSource->setNextReadPosition(std::clamp<juce::int64>(targetReaderSample, 0, totalReaderSamples));

    resamplerSource = std::make_unique<juce::ResamplingAudioSource>(readerSource.get(), false, 2);
    resamplerSource->setResamplingRatio(readerSampleRate / hostSampleRate);
    resamplerSource->prepareToPlay(kFeedChunkSize, hostSampleRate);
}

int YT2MP3AudioProcessor::AuditionEngine::fillRingChunkLocked(RingSlot& slot, int maxSamples)
{
    if (resamplerSource == nullptr || readerSource == nullptr || sourceAtEof)
        return 0;

    const int freeSpace = slot.fifo.getFreeSpace();
    const int toProduce = std::min({ maxSamples, freeSpace, kFeedChunkSize });
    if (toProduce <= 0)
        return 0;

    const juce::int64 readerPosBefore = readerSource->getNextReadPosition();
    if (readerPosBefore >= totalReaderSamples)
    {
        sourceAtEof = true;
        slot.eofReached.store(true, std::memory_order_release);
        return 0;
    }

    const juce::int64 remainingReaderSamples = totalReaderSamples - readerPosBefore;
    const double ratio = readerSampleRate / hostSampleRate;
    const int maxHostBeforeEof = static_cast<int>(std::ceil(static_cast<double>(remainingReaderSamples) / std::max(0.01, ratio)));
    const int validToProduce = std::min(toProduce, std::max(1, maxHostBeforeEof));

    feederScratchBuffer.clear(0, validToProduce);
    juce::AudioSourceChannelInfo info(&feederScratchBuffer, 0, validToProduce);
    resamplerSource->getNextAudioBlock(info);

    const auto scope = slot.fifo.write(validToProduce);
    const auto writeSlice = [&](int ringStart, int scratchOffset, int count)
    {
        if (count <= 0)
            return;

        slot.audio.copyFrom(0, ringStart, feederScratchBuffer, 0, scratchOffset, count);
        slot.audio.copyFrom(1, ringStart, feederScratchBuffer, 1, scratchOffset, count);

        const std::size_t basePos = static_cast<std::size_t>(ringStart);
        for (int i = 0; i < count; ++i)
        {
            const double sec = static_cast<double>(currentHostSamplePos + scratchOffset + i) / hostSampleRate;
            slot.posSeconds[basePos + static_cast<std::size_t>(i)] = sec;
        }
    };

    writeSlice(scope.startIndex1, 0, scope.blockSize1);
    writeSlice(scope.startIndex2, scope.blockSize1, scope.blockSize2);

    const int written = scope.blockSize1 + scope.blockSize2;
    currentHostSamplePos += written;

    if (readerSource->getNextReadPosition() >= totalReaderSamples || validToProduce < toProduce)
    {
        sourceAtEof = true;
        slot.eofReached.store(true, std::memory_order_release);
    }

    return written;
}

void YT2MP3AudioProcessor::AuditionEngine::resetAndPrefillRingLocked(double targetSeconds)
{
    const int nextIdx = findFreeRingIndexLocked();
    RingSlot& slot = rings[static_cast<std::size_t>(nextIdx)];

    slot.fifo.reset();
    slot.eofReached.store(false, std::memory_order_relaxed);
    sourceAtEof = false;
    currentHostSamplePos = static_cast<std::int64_t>(std::llround(std::max(0.0, targetSeconds) * hostSampleRate));

    int prefilled = 0;
    while (prefilled < kInitialPrefillSamples && !sourceAtEof)
    {
        const int chunk = fillRingChunkLocked(slot, kFeedChunkSize);
        if (chunk <= 0)
            break;
        prefilled += chunk;
    }

    activeRingIdx.store(nextIdx, std::memory_order_seq_cst);
}

int YT2MP3AudioProcessor::AuditionEngine::useTimeSlice()
{
    std::lock_guard<std::mutex> lock(controlMutex);
    if (resamplerSource == nullptr || !audioLoaded.load(std::memory_order_relaxed))
        return 20;

    RingSlot& slot = rings[static_cast<std::size_t>(activeRingIdx.load(std::memory_order_relaxed))];
    if (sourceAtEof || slot.fifo.getFreeSpace() < kFeedChunkSize)
        return auditionPlaying.load(std::memory_order_relaxed) ? 2 : 15;

    fillRingChunkLocked(slot, kFeedChunkSize);
    return (slot.fifo.getFreeSpace() >= kFeedChunkSize && !sourceAtEof) ? 0 : 2;
}

void YT2MP3AudioProcessor::AuditionEngine::renderBlock(juce::AudioBuffer<float>& outputBuffer) noexcept
{
    // Lock-free, zero-allocation fast-path exit when idle (< 0.1% DSP load).
    if (!auditionPlaying.load(std::memory_order_relaxed))
    {
        lastConsumedRingIdx = -1;
        return;
    }

    const int numSamples = outputBuffer.getNumSamples();
    const int numChannels = outputBuffer.getNumChannels();
    if (numSamples <= 0 || numChannels <= 0)
        return;

    // Hazard-index handshake guaranteeing TimeSliceThread never resets our ring slot mid-read.
    int idx = activeRingIdx.load(std::memory_order_acquire);
    for (;;)
    {
        audioThreadReadingIdx.store(idx, std::memory_order_seq_cst);
        const int confirmed = activeRingIdx.load(std::memory_order_seq_cst);
        if (confirmed == idx)
            break;
        idx = confirmed;
    }
    ScopedAudioReaderGuard guard(audioThreadReadingIdx);

    if (idx != lastConsumedRingIdx)
    {
        lastConsumedRingIdx = idx;
        fadeInSamplesRemaining = kFadeInSamples;
    }

    RingSlot& slot = rings[static_cast<std::size_t>(idx)];
    const int available = slot.fifo.getNumReady();
    const int toRead = std::min(numSamples, available);

    const float targetGain = previewGain.load(std::memory_order_relaxed);
    constexpr float kGainSmoothAlpha = 0.005f;

    if (toRead > 0)
    {
        const auto scope = slot.fifo.read(toRead);
        double latestPosSec = playheadSeconds.load(std::memory_order_relaxed);

        const float* srcL = slot.audio.getReadPointer(0);
        const float* srcR = slot.audio.getReadPointer(1);
        float* dstL = outputBuffer.getWritePointer(0);
        float* dstR = (numChannels >= 2) ? outputBuffer.getWritePointer(1) : nullptr;

        int outOffset = 0;
        const auto mixSlice = [&](int ringStart, int count)
        {
            for (int i = 0; i < count; ++i)
            {
                currentSmoothedGain += kGainSmoothAlpha * (targetGain - currentSmoothedGain);
                float env = currentSmoothedGain;
                if (fadeInSamplesRemaining > 0)
                {
                    const float ramp = 1.0f - (static_cast<float>(fadeInSamplesRemaining) / static_cast<float>(kFadeInSamples));
                    env *= ramp;
                    --fadeInSamplesRemaining;
                }

                const int rIdx = ringStart + i;
                const int wIdx = outOffset + i;
                const float l = srcL[rIdx] * env;
                const float r = srcR[rIdx] * env;

                if (dstR != nullptr)
                {
                    dstL[wIdx] += l;
                    dstR[wIdx] += r;
                }
                else
                {
                    dstL[wIdx] += 0.5f * (l + r);
                }

                latestPosSec = slot.posSeconds[static_cast<std::size_t>(rIdx)];
            }
            outOffset += count;
        };

        if (scope.blockSize1 > 0)
            mixSlice(scope.startIndex1, scope.blockSize1);
        if (scope.blockSize2 > 0)
            mixSlice(scope.startIndex2, scope.blockSize2);

        playheadSeconds.store(latestPosSec, std::memory_order_relaxed);
    }

    if (toRead < numSamples && slot.eofReached.load(std::memory_order_acquire) && slot.fifo.getNumReady() == 0)
    {
        auditionPlaying.store(false, std::memory_order_release);
        playbackEnded.store(true, std::memory_order_release);
    }
}

juce::String YT2MP3AudioProcessor::AuditionEngine::getLoadedFilePath() const
{
    std::lock_guard<std::mutex> lock(controlMutex);
    return currentFilePath;
}

void YT2MP3AudioProcessor::AuditionEngine::setPreviewGain(float linearGain) noexcept
{
    previewGain.store(std::clamp(linearGain, 0.0f, 2.0f), std::memory_order_relaxed);
}

//==============================================================================
// YT2MP3AudioProcessor
//==============================================================================
YT2MP3AudioProcessor::YT2MP3AudioProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true))
{
    pipelineController.setPreFileMutationCallback([this](const std::string& pathAboutToMutate)
    {
        bool wasPlaying = false;
        double posSeconds = 0.0;
        const juce::String targetPath = juce::String::fromUTF8(pathAboutToMutate.c_str());
        if (!auditionEngine.releaseIfFileMatches(targetPath, wasPlaying, posSeconds))
            return;

        std::lock_guard<std::mutex> lock(stateMutex);
        pendingRenameResume.active = true;
        if (juce::File(juce::String::fromUTF8(currentTrackRecord.mp3Path.c_str())) == juce::File(targetPath))
            pendingRenameResume.videoId = currentTrackRecord.videoId;
        else
            pendingRenameResume.videoId.clear();
        pendingRenameResume.wasPlaying = wasPlaying;
        pendingRenameResume.posSeconds = posSeconds;
    });
}

YT2MP3AudioProcessor::~YT2MP3AudioProcessor()
{
    pipelineController.setPreFileMutationCallback(nullptr);
    pipelineController.shutdown();
    auditionEngine.shutdown();
}

juce::String YT2MP3AudioProcessor::getDefaultCacheDirectory()
{
    return juce::File::getSpecialLocation(juce::File::userMusicDirectory)
        .getChildFile("YT2MP3")
        .getChildFile("Cache")
        .getFullPathName();
}

const juce::String YT2MP3AudioProcessor::getName() const
{
    return JucePlugin_Name;
}

bool YT2MP3AudioProcessor::acceptsMidi() const
{
    return false;
}

bool YT2MP3AudioProcessor::producesMidi() const
{
    return false;
}

bool YT2MP3AudioProcessor::isMidiEffect() const
{
    return false;
}

double YT2MP3AudioProcessor::getTailLengthSeconds() const
{
    return 0.0;
}

int YT2MP3AudioProcessor::getNumPrograms()
{
    return 1;
}

int YT2MP3AudioProcessor::getCurrentProgram()
{
    return 0;
}

void YT2MP3AudioProcessor::setCurrentProgram(int index)
{
    juce::ignoreUnused(index);
}

const juce::String YT2MP3AudioProcessor::getProgramName(int index)
{
    juce::ignoreUnused(index);
    return {};
}

void YT2MP3AudioProcessor::changeProgramName(int index, const juce::String& newName)
{
    juce::ignoreUnused(index, newName);
}

void YT2MP3AudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    auditionEngine.prepare(sampleRate, samplesPerBlock);
}

void YT2MP3AudioProcessor::releaseResources()
{
    auditionEngine.release();
}

bool YT2MP3AudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto& mainOut = layouts.getMainOutputChannelSet();
    if (mainOut != juce::AudioChannelSet::mono() && mainOut != juce::AudioChannelSet::stereo())
        return false;

    return layouts.getMainInputChannelSet() == mainOut;
}

void YT2MP3AudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;
    juce::ignoreUnused(midiMessages);

    const int totalNumInputChannels = getTotalNumInputChannels();
    const int totalNumOutputChannels = getTotalNumOutputChannels();
    for (int ch = totalNumInputChannels; ch < totalNumOutputChannels; ++ch)
        buffer.clear(ch, 0, buffer.getNumSamples());

    auditionEngine.renderBlock(buffer);
}

bool YT2MP3AudioProcessor::hasEditor() const
{
    return true;
}

juce::AudioProcessorEditor* YT2MP3AudioProcessor::createEditor()
{
    return new YT2MP3PluginEditor(*this);
}

void YT2MP3AudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    juce::XmlElement xml(kStateXmlTag);
    xml.setAttribute(kAttrPreviewGain, static_cast<double>(getPreviewGain()));

    const yt2mp3::AppSettings currentSettings = getAppSettings();
    xml.setAttribute(kAttrCacheDir, juce::String(currentSettings.cacheDirectory));
    xml.setAttribute(kAttrYtdlpPath, juce::String(currentSettings.ytdlpPath));
    xml.setAttribute(kAttrFfmpegPath, juce::String(currentSettings.ffmpegPath));

    {
        std::lock_guard<std::mutex> lock(stateMutex);
        xml.setAttribute(kAttrLastUrl, lastSourceUrl);
        xml.setAttribute(kAttrLastVideoId, juce::String(currentTrackRecord.videoId));
        xml.setAttribute(kAttrLastMp3Path, juce::String(currentTrackRecord.mp3Path));
    }

    copyXmlToBinary(xml, destData);
}

void YT2MP3AudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    if (data == nullptr || sizeInBytes <= 0)
        return;

    const std::unique_ptr<juce::XmlElement> xml(getXmlFromBinary(data, sizeInBytes));
    if (xml == nullptr || !xml->hasTagName(kStateXmlTag))
        return;

    setPreviewGain(static_cast<float>(xml->getDoubleAttribute(kAttrPreviewGain, 1.0)));

    yt2mp3::AppSettings restoredSettings = getAppSettings();
    if (xml->hasAttribute(kAttrCacheDir))
    {
        const juce::String savedCacheDir = xml->getStringAttribute(kAttrCacheDir);
        restoredSettings.cacheDirectory = savedCacheDir.isNotEmpty()
            ? savedCacheDir.toStdString()
            : getDefaultCacheDirectory().toStdString();
    }
    if (xml->hasAttribute(kAttrYtdlpPath))
        restoredSettings.ytdlpPath = xml->getStringAttribute(kAttrYtdlpPath).toStdString();
    if (xml->hasAttribute(kAttrFfmpegPath))
        restoredSettings.ffmpegPath = xml->getStringAttribute(kAttrFfmpegPath).toStdString();

    if (restoredSettings != getAppSettings())
        setAppSettings(restoredSettings);

    juce::String mp3ToReload;
    {
        std::lock_guard<std::mutex> lock(stateMutex);
        lastSourceUrl = xml->getStringAttribute(kAttrLastUrl);
        currentTrackRecord.videoId = xml->getStringAttribute(kAttrLastVideoId).toStdString();
        mp3ToReload = xml->getStringAttribute(kAttrLastMp3Path);
        currentTrackRecord.mp3Path = mp3ToReload.toStdString();
    }

    if (mp3ToReload.isNotEmpty() && juce::File(mp3ToReload).existsAsFile())
        loadAudioFile(mp3ToReload);
}

bool YT2MP3AudioProcessor::loadAudioFile(const juce::String& filePath)
{
    return auditionEngine.loadFile(filePath);
}

void YT2MP3AudioProcessor::clearAudioFile()
{
    auditionEngine.clearFile();
}

void YT2MP3AudioProcessor::playAudition()
{
    auditionEngine.play();
}

void YT2MP3AudioProcessor::pauseAudition()
{
    auditionEngine.pause();
}

void YT2MP3AudioProcessor::stopAudition()
{
    auditionEngine.stop();
}

void YT2MP3AudioProcessor::togglePlayPause()
{
    if (isAuditionPlaying())
        pauseAudition();
    else
        playAudition();
}

void YT2MP3AudioProcessor::seekToNormalized(double normalizedPosition)
{
    const double clamped = std::clamp(normalizedPosition, 0.0, 1.0);
    const double dur = getLoadedDurationSeconds();
    if (dur > 0.0)
        seekToSeconds(clamped * dur);
}

void YT2MP3AudioProcessor::seekToSeconds(double positionSeconds)
{
    auditionEngine.seekToSeconds(positionSeconds);
}

bool YT2MP3AudioProcessor::isAuditionPlaying() const noexcept
{
    return auditionEngine.isPlaying();
}

bool YT2MP3AudioProcessor::hasLoadedAudio() const noexcept
{
    return auditionEngine.isLoaded();
}

bool YT2MP3AudioProcessor::consumePlaybackEndedFlag() noexcept
{
    return auditionEngine.consumePlaybackEnded();
}

double YT2MP3AudioProcessor::getPlayheadNormalized() const noexcept
{
    const double dur = getLoadedDurationSeconds();
    if (dur <= 0.0)
        return 0.0;
    return std::clamp(getPlayheadSeconds() / dur, 0.0, 1.0);
}

double YT2MP3AudioProcessor::getPlayheadSeconds() const noexcept
{
    return auditionEngine.getPlayheadSeconds();
}

double YT2MP3AudioProcessor::getLoadedDurationSeconds() const noexcept
{
    return auditionEngine.getDurationSeconds();
}

juce::String YT2MP3AudioProcessor::getLoadedFilePath() const
{
    return auditionEngine.getLoadedFilePath();
}

void YT2MP3AudioProcessor::setPreviewGain(float linearGain) noexcept
{
    auditionEngine.setPreviewGain(linearGain);
}

float YT2MP3AudioProcessor::getPreviewGain() const noexcept
{
    return auditionEngine.getPreviewGain();
}

yt2mp3::PipelineController& YT2MP3AudioProcessor::getPipelineController() noexcept
{
    return pipelineController;
}

const yt2mp3::PipelineController& YT2MP3AudioProcessor::getPipelineController() const noexcept
{
    return pipelineController;
}

yt2mp3::AppSettings YT2MP3AudioProcessor::getAppSettings() const
{
    return pipelineController.getSettings();
}

void YT2MP3AudioProcessor::setAppSettings(const yt2mp3::AppSettings& settings)
{
    pipelineController.applySettings(settings);
}

void YT2MP3AudioProcessor::setLastSourceUrl(const juce::String& url)
{
    std::lock_guard<std::mutex> lock(stateMutex);
    lastSourceUrl = url;
}

juce::String YT2MP3AudioProcessor::getLastSourceUrl() const
{
    std::lock_guard<std::mutex> lock(stateMutex);
    return lastSourceUrl;
}

void YT2MP3AudioProcessor::setCurrentTrackRecord(const yt2mp3::TrackRecord& record)
{
    std::lock_guard<std::mutex> lock(stateMutex);
    currentTrackRecord = record;
}

yt2mp3::TrackRecord YT2MP3AudioProcessor::getCurrentTrackRecord() const
{
    std::lock_guard<std::mutex> lock(stateMutex);
    return currentTrackRecord;
}

bool YT2MP3AudioProcessor::consumePendingRenameResume(const std::string& videoId,
                                                      bool& outWasPlaying,
                                                      double& outPosSeconds)
{
    outWasPlaying = false;
    outPosSeconds = 0.0;

    std::lock_guard<std::mutex> lock(stateMutex);
    if (!pendingRenameResume.active)
        return false;

    if (!pendingRenameResume.videoId.empty() && !videoId.empty()
        && pendingRenameResume.videoId != videoId)
    {
        return false;
    }

    outWasPlaying = pendingRenameResume.wasPlaying;
    outPosSeconds = pendingRenameResume.posSeconds;
    pendingRenameResume = {};
    return true;
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new YT2MP3AudioProcessor();
}
