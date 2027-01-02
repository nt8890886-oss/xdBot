#include "../includes.hpp"
#include "../ui/game_ui.hpp"
#ifdef GEODE_IS_IOS
#include "../hacks/clickbot.hpp"
#endif
#include "../utils/subprocess.hpp"

#include <Geode/modify/FMODAudioEngine.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/EndLevelLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/CCScheduler.hpp>
#include <Geode/modify/CCParticleSystemQuad.hpp>
#include <Geode/modify/CCCircleWave.hpp>
#include <Geode/utils/web.hpp>

#include <sstream>
#include <filesystem>
#include <fstream>

class $modify(CCParticleSystemQuad) {

    static CCParticleSystemQuad* create(const char* v1, bool v2) {
        CCParticleSystemQuad* ret = CCParticleSystemQuad::create(v1, v2);
        if (!Global::get().renderer.recording) return ret;

        if (std::string_view(v1) == "levelComplete01.plist" && Mod::get()->getSavedValue<bool>("render_hide_levelcomplete"))
            ret->setVisible(false);

        return ret;
    }

};

class $modify(CCCircleWave) {

    static CCCircleWave* create(float v1, float v2, float v3, bool v4, bool v5) {
        CCCircleWave* ret = CCCircleWave::create(v1, v2, v3, v4, v5);

        if (!Global::get().renderer.recording || !PlayLayer::get()->m_levelEndAnimationStarted) return ret;

        if (Mod::get()->getSavedValue<bool>("render_hide_levelcomplete"))
            ret->setVisible(false);

        return ret;
    }

};

class $modify(PlayLayer) {

    void showCompleteText() {
        PlayLayer::showCompleteText();
        if (!Global::get().renderer.recording) return;

        if (m_levelEndAnimationStarted && Mod::get()->getSavedValue<bool>("render_hide_levelcomplete")) {
            for (CCNode* node : CCArrayExt<CCNode*>(getChildren())) {
                CCSprite* spr = typeinfo_cast<CCSprite*>(node);
                if (!spr) continue;
                if (!isSpriteFrameName(spr, "GJ_levelComplete_001.png")) continue;
                spr->setVisible(false);
            }
        }
    }
    
};

class $modify(EndLevelLayer) {
    
    void customSetup() {
        EndLevelLayer::customSetup();

        if (!PlayLayer::get()) return;
        if (Global::get().renderer.recording && PlayLayer::get()->m_levelEndAnimationStarted && Mod::get()->getSavedValue<bool>("render_hide_endscreen")) {
            Loader::get()->queueInMainThread([this] {
                setVisible(false);
            });
        }
    }

};

class $modify(FMODAudioEngine) {

    int playEffect(std::string path, float speed, float p2, float volume) {
        if (path == "explode_11.ogg" && Global::get().renderer.recording) return 0;

        if (path != "playSound_01.ogg" || !Global::get().renderer.recordingAudio)
            return FMODAudioEngine::playEffect(path, speed, p2, volume);

        return 0;
    }

};

class $modify(GJBaseGameLayer) {
#ifdef GEODE_IS_IOS
    void handleButton(bool hold, int button, bool player2) {
        GJBaseGameLayer::handleButton(hold, button, player2);

        auto& g = Global::get();
        auto& r = g.renderer;
        PlayLayer* pl = PlayLayer::get();
        if (!r.recording || !pl || pl->m_isPaused || g.state != state::playing) return;
        if (button < 1 || button > 3 || (!hold && g.clickbotOnlyHolding)) return;

        std::string id = std::string(hold ? "hold_" : "release_") + buttonInts.at(button);
        ClickSetting settings = matjson::Serialize<ClickSetting>::from_json(g.mod->getSavedValue<matjson::Value>(id));
        float gain = (settings.volume / 100.f) * (g.mod->getSavedValue<int64_t>("clickbot_volume") / 100.f);
        if (settings.disabled || gain <= 0.f) return;

        // Vị trí trong video, không phải thời gian thực
        double time = 0.0;
        if (r.iosLastTime >= 0.0)
            time = r.iosVideoTime - 1.0 / r.fps + (pl->m_gameState.m_levelTime - r.iosLastTime);

        std::error_code ec;
        std::filesystem::path sound = settings.path;
        if (!std::filesystem::exists(sound, ec))
            sound = std::filesystem::path(g.mod->getResourcesDir().string()) / fmt::format("default_{}.mp3", id);

        r.iosClicks.push_back({ time, sound.string(), gain });
    }
#endif

    void update(float dt) {
        GJBaseGameLayer::update(dt);
        auto& g = Global::get();

        PlayLayer* pl = PlayLayer::get();

        if ((!g.renderer.recording && !g.renderer.recordingAudio) || !pl) return;
        
        int frame = Global::getCurrentFrame();

#ifdef GEODE_IS_IOS
        if (g.renderer.recording)
#else
        if (g.renderer.recording && frame % static_cast<int>(Global::getTPS() / g.renderer.fps) == 0)
#endif
            return g.renderer.handleRecording(pl, frame);

        if (g.renderer.recordingAudio && !g.renderer.startedAudio) {
            return g.renderer.startAudio(pl);
        }

        if (g.renderer.recordingAudio && frame % static_cast<int>(Global::getTPS() / g.renderer.fps) == 0)
            return g.renderer.handleAudioRecording(pl, frame);
    }
};

float leftOver = 0.f;

#ifdef GEODE_IS_IOS
static std::string clockText(double seconds) {
    int t = static_cast<int>(seconds);
    return fmt::format("{}:{:02}", t / 60, t % 60);
}

// Overlay gắn vào scene (không phải PlayLayer) nên không lọt vào video
static void updateRenderEta() {
    auto& r = Global::get().renderer;
    auto scene = CCDirector::get()->getRunningScene();
    if (!scene) return;

    auto root = scene->getChildByID("render-overlay"_spr);
    PlayLayer* pl = PlayLayer::get();
    if (!r.recording || !pl) {
        if (root) root->removeFromParent();
        return;
    }

    auto win = CCDirector::get()->getWinSize();
    float barWidth = win.width * 0.48f;

    if (!root) {
        root = CCNode::create();
        root->setID("render-overlay"_spr);
        scene->addChild(root, 1000);

        auto text = [&](char const* id, float x, float y, float scale) {
            auto label = CCLabelBMFont::create("", "bigFont.fnt");
            label->setID(id);
            label->setScale(scale);
            label->setPosition({ x, y });
            root->addChild(label);
        };
        text("info", win.width / 2, win.height * 0.57f, 0.35f);
        text("diag", win.width / 2, win.height * 0.445f, 0.22f);

        auto box = [&](ccColor4B color, float w, float h, int z, char const* id) {
            auto layer = CCLayerColor::create(color, w, h);
            layer->setPosition({ (win.width - barWidth) / 2 - (w - barWidth) / 2, win.height * 0.5f - h / 2 });
            layer->setID(id);
            root->addChild(layer, z);
        };
        box({ 0, 0, 0, 255 }, barWidth + 6.f, 15.f, 0, "outline");
        box({ 255, 255, 255, 255 }, barWidth + 4.f, 13.f, 1, "border");
        box({ 20, 20, 80, 255 }, barWidth, 9.f, 2, "groove");
        box({ 255, 255, 255, 255 }, barWidth, 9.f, 3, "fill");
    }

    float percent = std::clamp(pl->getCurrentPercent(), 0.f, 100.f);
    double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - r.iosStart).count();
    double video = static_cast<double>(r.iosFrameCount) / r.fps;
    double speed = elapsed > 0.0 ? video / elapsed : 0.0;

    // Tổng số khung không biết trước nên ước tính từ % của level
    std::string left = "estimating...";
    if (percent >= 1.f && elapsed >= 2.0 && speed > 0.0) {
        double remaining = video * (100.0 - percent) / percent;
        left = clockText(remaining / speed) + " left";
    }

    auto label = [&](char const* id, std::string const& text) {
        static_cast<CCLabelBMFont*>(root->getChildByID(id))->setString(text.c_str());
    };
    label("info", fmt::format("{:.1f}%  |  {:.2f}x  |  {} elapsed  |  {}", percent, speed, clockText(elapsed), left));
    label("diag", fmt::format("frames {}  draw {:.1f}s  read {:.1f}s  queue {:.1f}s",
        r.iosFrameCount, r.iosVisitTime, r.iosReadTime, r.iosWaitTime));
    root->getChildByID("fill")->setContentSize({ barWidth * percent / 100.f, 9.f });
}
#endif

class $modify(CCScheduler) {

    void update(float dt) {
#ifdef GEODE_IS_IOS
        if (!Global::get().renderer.recording) updateRenderEta();
#endif
        Renderer& r = Global::get().renderer;
        if (!r.recording) return CCScheduler::update(dt);

        r.changeRes(false);

        using namespace std::literals;
        
        float newDt = 1.f / Global::getTPS();

        auto startTime = std::chrono::high_resolution_clock::now();

#ifdef GEODE_IS_IOS
        updateRenderEta();
        // Chạy nhiều tick nhất có thể trong mỗi khung màn hình
        PlayLayer* pl = PlayLayer::get();
        if (!pl || pl->m_isPaused) CCScheduler::update(dt);
        else do {
            CCScheduler::update(newDt);
            pl = PlayLayer::get();
        } while (r.recording && pl && !pl->m_isPaused
            && std::chrono::high_resolution_clock::now() - startTime < 200ms);
        if (r.recording)
            r.iosLoopTime += std::chrono::duration<double>(std::chrono::high_resolution_clock::now() - startTime).count();

        r.changeRes(true);
        return;
#endif
        int mult = static_cast<int>((dt + leftOver) / newDt);

        for (int i = 0; i < mult; ++i) {
            CCScheduler::update(newDt);
            if (std::chrono::high_resolution_clock::now() - startTime > 33.333ms) {
                mult = i + 1;
                break;
            }
        }
        
        leftOver += (dt - newDt * mult);

        r.changeRes(true);
    }

};

bool Renderer::shouldUseAPI() {
    #ifdef GEODE_IS_WINDOWS

    bool foundApi = Loader::get()->isModLoaded("eclipse.ffmpeg-api");
    std::filesystem::path ffmpegPath = std::filesystem::path(Mod::get()->getSettingValue<asp::fs::Path>("ffmpeg_path").string());
    bool foundExe = std::filesystem::exists(ffmpegPath) && ffmpegPath.filename().string() == "ffmpeg.exe";

    return !foundExe && foundApi;

#else

    return true;

#endif

}

bool Renderer::toggle() {
    auto& g = Global::get();
    if (Loader::get()->isModLoaded("syzzi.click_between_frames")) {
        FLAlertLayer::create("Render", "Disable CBF in Geode to render a level.", "OK")->show();
        return false;
    }

    bool foundApi = Loader::get()->isModLoaded("eclipse.ffmpeg-api");
    std::filesystem::path ffmpegPath = std::filesystem::path(Mod::get()->getSettingValue<asp::fs::Path>("ffmpeg_path").string());
    bool foundExe = std::filesystem::exists(ffmpegPath) && ffmpegPath.filename().string() == "ffmpeg.exe";

    g.renderer.usingApi = Renderer::shouldUseAPI();

    if (g.renderer.recording || g.renderer.recordingAudio) {
        g.renderer.recordingAudio ? g.renderer.stopAudio() : g.renderer.stop(Global::getCurrentFrame());
    }
    else {
        
#ifdef GEODE_IS_WINDOWS
        if (!foundExe && !foundApi) {
            geode::createQuickPopup(
                "Error",
                "<cl>FFmpeg</c> not found, set the path to the .exe in mod settings or install FFmpeg API.\nOpen download link?",
                "Cancel", "Yes",
                [](auto, bool btn2) {
                    if (btn2) {
                        FLAlertLayer::create("Info", "Unzip the downloaded file and look for <cl>ffmpeg.exe</c> in the 'bin' folder.", "Ok")->show();
                        utils::web::openLinkInBrowser("https://www.gyan.dev/ffmpeg/builds/ffmpeg-git-essentials.7z");
                    }
                }
            );
            return false;
        }

        g.renderer.ffmpegPath = ffmpegPath.string();
#elif !defined(GEODE_IS_IOS)
        if (!foundApi) {
            FLAlertLayer::create("Error", "<cl>FFmpeg API</c> not found. Download it to render a level.", "Ok")->show();
            return false;
        }
#endif

        if (!PlayLayer::get()) {
            FLAlertLayer::create("Warning", "<cl>Open a level</c> to start rendering it.", "Ok")->show();
            return false;
        }

        std::filesystem::path path = std::filesystem::path(Mod::get()->getSettingValue<asp::fs::Path>("render_folder").string());

        if (std::filesystem::exists(path))
            g.renderer.start();
        else {
            if (utils::file::createDirectoryAll(path.string()).isOk())
                g.renderer.start();
            else {
                FLAlertLayer::create("Error", "There was an error getting the renders folder. ID: 11", "Ok")->show();
                return false;
            }
        }
    }

    Interface::updateLabels();

    return true;
}

void Renderer::start() {
    PlayLayer* pl = PlayLayer::get();
    GameManager* gm = GameManager::sharedState();
    Mod* mod = Mod::get();
    fmod = FMODAudioEngine::sharedEngine();

    fps = std::stoi(mod->getSavedValue<std::string>("render_fps"));
    codec = mod->getSavedValue<std::string>("render_codec");
    bitrate = mod->getSavedValue<std::string>("render_bitrate") + "M";
    extraArgs = mod->getSavedValue<std::string>("render_args");
    videoArgs = mod->getSavedValue<std::string>("render_video_args");
    extraAudioArgs = mod->getSavedValue<std::string>("render_audio_args");
    SFXVolume = mod->getSavedValue<double>("render_sfx_volume");
    musicVolume = mod->getSavedValue<double>("render_music_volume");
    stopAfter = geode::utils::numFromString<float>(mod->getSavedValue<std::string>("render_seconds_after")).unwrapOr(0.f);
    audioMode = AudioMode::Off;
    std::string extension = mod->getSavedValue<std::string>("render_file_extension");
#ifdef GEODE_IS_IOS
    extension = ".mp4";
#endif

    if (mod->getSavedValue<bool>("render_only_song")) audioMode = AudioMode::Song;
    if (mod->getSavedValue<bool>("render_record_audio")) audioMode = AudioMode::Record;

    auto now = std::chrono::system_clock::now();
    auto duration = now.time_since_epoch();
    auto timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();
    
    std::string filename = fmt::format("render_{}_{}{}", std::string_view(pl->m_level->m_levelName), std::to_string(timestamp), extension);
    std::string path = (std::filesystem::path(Mod::get()->getSettingValue<asp::fs::Path>("render_folder").string()) / filename).string();

    width = std::stoi(mod->getSavedValue<std::string>("render_width2"));
    height = std::stoi(mod->getSavedValue<std::string>("render_height"));

    if (width % 2 != 0)
        width++;
    if (height % 2 != 0)
        height++;

    renderer.width = width;
    renderer.height = height;
    ogRes = cocos2d::CCEGLView::get()->getDesignResolutionSize();
    ogScaleX = cocos2d::CCEGLView::get()->m_fScaleX;
    ogScaleY = cocos2d::CCEGLView::get()->m_fScaleY;

    dontRender = true;
    recording = true;
    frameHasData = false;
    levelFinished = false;
    startedAudio = false;
    timeAfter = 0.f;
    finishFrame = 0;
    pauseAttempts = 0;
    lastFrame_t = extra_t = 0;

    if (!pl->m_levelEndAnimationStarted && pl->m_isPaused)
        Global::get().restart = true;

    if (Global::get().state != state::playing && !Global::get().macro.inputs.empty())
        Macro::togglePlaying();

    std::string songFile = pl->m_level->getAudioFileName();
    if (pl->m_level->m_songID == 0)
        songFile = cocos2d::CCFileUtils::sharedFileUtils()->fullPathForFilename(songFile.c_str(), false);

    float songOffset = pl->m_levelSettings->m_songOffset + (fmod->m_musicOffset / 1000.f) + (levelStartFrame / Global::getTPS());
    bool fadeIn = pl->m_levelSettings->m_fadeIn;
    bool fadeOut = pl->m_levelSettings->m_fadeOut;
    int bitrateApi = geode::utils::numFromString<int64_t>(mod->getSavedValue<std::string>("render_bitrate")).unwrapOr(30) * 1000000;

#ifdef GEODE_IS_IOS
    currentFrame.resize(width * height * 4, 0);
#else
    currentFrame.resize(width * height * 3, 0);
#endif
    renderedFrames.clear();
#ifdef GEODE_IS_IOS
    iosRepeat = 1;
    iosLastTime = -1.0;
    iosVideoTime = 0.0;
    iosFrameCount = 0;
    iosClicks.clear();
    {
        std::lock_guard guard(lock);
        for (auto& item : iosQueue) IOSRecorder::releaseBuffer(item.buffer);
        iosQueue.clear();
        iosFree.clear();
    }
    iosCaptureTime = 0.0;
    iosGrabber.reset();
    iosGrabberTried = iosZeroCopy = false;
    iosReady = nullptr;
    iosWaitTime = 0.0;
    iosVisitTime = iosReadTime = iosLoopTime = 0.0;
    iosStart = std::chrono::steady_clock::now();
#endif
    renderer.begin();
    changeRes(false);

    ffmpeg::RenderSettings settings;
    settings.m_pixelFormat = ffmpeg::PixelFormat::RGB24;
    settings.m_codec = codec;
    settings.m_bitrate = bitrateApi;
    settings.m_width = width;
    settings.m_height = height;
    settings.m_fps = fps;
    settings.m_outputFile = path;
    settings.m_colorspaceFilters = videoArgs;

    if (!Mod::get()->setSavedValue("first_render_", true)) {
        FLAlertLayer::create(
            "Warning",
            "If you have a macro for the level, <cl>let it run</c> to allow the level to render.",
            "Ok"
        )->show();
    }

    std::thread([&, path, songFile, songOffset, fadeIn, fadeOut, extension, bitrateApi, settings]() {
        if (!codec.empty()) codec = "-c:v " + codec + " ";
        if (!bitrate.empty()) bitrate = "-b:v " + bitrate + " ";
        if (extraArgs.empty()) extraArgs = "-pix_fmt yuv420p";
        if (videoArgs.empty()) videoArgs = "colorspace=all=bt709:iall=bt470bg:fast=1";

        float fadeInTime = geode::utils::numFromString<float>(Mod::get()->getSavedValue<std::string>("render_fade_in_time")).unwrapOr(0.f);
        bool fadeInVideo = Mod::get()->getSavedValue<bool>("render_fade_in") && fadeInTime != 0.f;
        float fadeOutTime = geode::utils::numFromString<float>(Mod::get()->getSavedValue<std::string>("render_fade_out_time")).unwrapOr(0.f);
        bool fadeOutVideo = Mod::get()->getSavedValue<bool>("render_fade_out") && fadeOutTime != 0.f;

        std::string fadeArgs;
        std::string command;
        #ifdef GEODE_IS_WINDOWS
        subprocess::Popen process;
        #endif

        if (fadeInVideo)
            fadeArgs = fmt::format(",fade=t=in:st=0:d={}", fadeInTime);

#ifdef GEODE_IS_IOS
        {
            std::string error = iosRecorder.init(path, width, height, fps, bitrateApi);
            bool stopQueued = false;

            // Khi lỗi vẫn tiếp tục nhận (và bỏ) khung hình cho tới khi main thread dừng render,
            // nếu không captureFrame() sẽ chờ mãi.
            double encodeTime = 0.0;
            while (true) {
                if (!error.empty() && !stopQueued) {
                    stopQueued = true;
                    Loader::get()->queueInMainThread([] {
                        auto& r = Global::get().renderer;
                        if (r.recording) r.stop(Global::getCurrentFrame());
                    });
                }

                std::unique_lock guard(lock);
                iosSignal.wait_for(guard, std::chrono::milliseconds(5), [this] { return !iosQueue.empty(); });
                if (iosQueue.empty()) {
                    if (!(recording || pause || recordingAudio)) break;
                    continue;
                }
                auto item = std::move(iosQueue.front());
                iosQueue.pop_front();
                guard.unlock();
                iosSignal.notify_all();

                auto t0 = std::chrono::steady_clock::now();
                if (item.buffer) {
                    if (error.empty()) error = iosRecorder.writeBuffer(item.buffer, item.repeat);
                    else IOSRecorder::releaseBuffer(item.buffer);
                }
                else if (error.empty()) error = iosRecorder.writeFrame(item.pixels, item.repeat);
                encodeTime += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

                guard.lock();
                if (!item.pixels.empty()) iosFree.push_back(std::move(item.pixels));
            }

            auto finishStart = std::chrono::steady_clock::now();
            if (error.empty()) error = iosRecorder.finish();

            if (!error.empty()) {
                iosRecorder.cancel();
                std::error_code ec;
                std::filesystem::remove(path, ec);
                log::error("iOS render failed: {}", error);
                Loader::get()->queueInMainThread([error] {
                    FLAlertLayer::create("Render Error", error.c_str(), "Ok")->show();
                });
                return;
            }

            // Chỉ thêm tiếng click của replay, không có nhạc hay SFX
            double mixTime = 0.0, muxTime = 0.0;
            double writerFinish = std::chrono::duration<double>(std::chrono::steady_clock::now() - finishStart).count();
            if (!iosClicks.empty()) {
                auto mark = std::chrono::steady_clock::now();
                std::string wav = path + ".clicks.m4a";
                auto audioError = IOSRecorder::mixClicks(wav, iosClicks, static_cast<double>(iosFrameCount) / fps);
                mixTime = std::chrono::duration<double>(std::chrono::steady_clock::now() - mark).count();
                mark = std::chrono::steady_clock::now();
                if (audioError.empty()) audioError = IOSRecorder::addSong(path, wav, 0.0, 1.f);
                muxTime = std::chrono::duration<double>(std::chrono::steady_clock::now() - mark).count();
                std::error_code ec;
                std::filesystem::remove(wav, ec);
                if (!audioError.empty()) {
                    log::warn("iOS click audio: {}", audioError);
                    Loader::get()->queueInMainThread([audioError] {
                        FLAlertLayer::create("Saved Without Clicks", audioError.c_str(), "Ok")->show();
                    });
                }
            }

            auto now = std::chrono::steady_clock::now();
            double total = std::chrono::duration<double>(now - iosStart).count();
            double gameplay = std::max(0.0, iosLoopTime - iosVisitTime - iosReadTime - iosWaitTime);
            std::string report = fmt::format(
                "Video {:.1f}s, total {:.1f}s\ngame {:.1f}  draw {:.1f}  read {:.1f}\nqueue wait {:.1f}  screen {:.1f}\n"
                "encoder wait {:.1f}  convert {:.1f}  append {:.1f}\nfinish {:.1f}  clicks {:.1f}  mux {:.1f}\n{}",
                static_cast<double>(iosFrameCount) / fps, total, gameplay, iosVisitTime, iosReadTime,
                iosWaitTime, std::max(0.0, total - iosLoopTime), iosRecorder.waitTime, iosRecorder.convertTime,
                iosRecorder.appendTime, writerFinish, mixTime, muxTime, path);

            log::info("Render saved: {}", report);
            Loader::get()->queueInMainThread([report] {
                PlayLayer* pl = PlayLayer::get();
                if (pl && pl->m_hasCompletedLevel) pl->onQuit();
                FLAlertLayer::create(nullptr, "Render Saved", report.c_str(), "Ok", nullptr, 380.f)->show();
            });
            return;
        }
#endif

        if (usingApi) {
            auto res = ffmpeg.init(settings);
            if (res.isErr()) {
                Loader::get()->queueInMainThread([] {
                    // std::string err = res.unwrapErr();
                    FLAlertLayer::create("Error", "FFmpeg API failed to initialize: ", "Ok")->show();
                });

                audioMode = AudioMode::Off;
                return stop();
            }
            
        } else {
            #ifdef GEODE_IS_WINDOWS
            command = fmt::format(
                "\"{}\" -y -f rawvideo -pix_fmt rgb24 -s {}x{} -r {} -i - {}{}{} -vf \"vflip,{}{}\" -an \"{}\" ",
                ffmpegPath,
                std::to_string(width),
                std::to_string(height),
                std::to_string(fps),
                codec,
                bitrate,
                extraArgs,
                videoArgs,
                fadeArgs,
                path
            );

            log::info("Executing: {}", command);

            process = subprocess::Popen(command);
            #endif
        }

        while (recording || pause || recordingAudio || frameHasData) {
            lock.lock();
            if (frameHasData) {
                const std::vector<uint8_t> frame = currentFrame;
                frameHasData = false;
                lock.unlock();
                if (usingApi) {
                    auto res = ffmpeg.writeFrame(frame);
                    if (res.isErr()) {
                        Loader::get()->queueInMainThread([] {
                            FLAlertLayer::create("Error", "FFmpeg API failed: ", "Ok")->show();
                        });

                        audioMode = AudioMode::Off;
                        stop();
                        break;
                    }
                }
                #ifdef GEODE_IS_WINDOWS
                else
                    process.m_stdin.write(frame.data(), frame.size());
                #endif
            }
            else lock.unlock();
        }

        if (usingApi) {
            ffmpeg.stop();
        }
        else {
            #ifdef GEODE_IS_WINDOWS
            if (process.close()) {
                Loader::get()->queueInMainThread([] {
                    FLAlertLayer::create("Error", "There was an error saving the render. Wrong render Args.", "Ok")->show();
                });
                return;
            }
            #endif
        }

        Loader::get()->queueInMainThread([] {
            Notification::create("Saving Render...", NotificationIcon::Loading)->show();
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        if ((SFXVolume == 0.f && musicVolume == 0.f) || audioMode == AudioMode::Off || (audioMode == AudioMode::Song && !std::filesystem::exists(songFile)) || (audioMode == AudioMode::Record && !std::filesystem::exists("fmodoutput.wav"))) {
            if (audioMode != AudioMode::Off) {
                Loader::get()->queueInMainThread([] {
                    FLAlertLayer::create("Error", "Song File not found.", "Ok")->show();
                });

                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }

            Loader::get()->queueInMainThread([] {
                Notification::create("Render Saved Without Audio", NotificationIcon::Success)->show();
                if (!Mod::get()->getSavedValue<bool>("render_hide_endscreen")) return;
                if (PlayLayer* pl = PlayLayer::get())
                    if (EndLevelLayer* layer = pl->getChildByType<EndLevelLayer>(0))
                        layer->setVisible(true);
            });

            return;
        }

        std::filesystem::path tempPath = std::filesystem::path(path).parent_path() / ("temp_" + std::filesystem::path(path).filename().string());
        std::filesystem::path tempPathAudio = std::filesystem::path(((Mod::get()->getSaveDir() / "temp_audio_file.wav")).string());

        if (usingApi) {
            std::string file = audioMode == AudioMode::Song ? songFile : "fmodoutput.wav";
            auto res = ffmpeg::events::AudioMixer::mixVideoAudio(path, file, tempPath);
            log::debug("XD");
            if (res.isErr()) {
                Loader::get()->queueInMainThread([] {
                    FLAlertLayer::create("Error", "FFmpeg failed to add audio: ", "Ok")->show();
                });
                return;
            }
        }
        else {
            #ifdef GEODE_IS_WINDOWS

            double totalTime = lastFrame_t;
            if (fadeOutTime > totalTime) fadeOutTime = totalTime / 2;
            float fadeOutStart = totalTime - fadeOutTime;

            if (fadeOutVideo) {
                command = fmt::format("\"{}\" -i \"{}\" -vf \"fade=t=out:st={}:d={}\" {}{}-c:a copy \"{}\"", ffmpegPath, path, fadeOutStart, std::to_string(fadeOutTime), codec, bitrate, path + "_temp" + extension);

                log::info("Executing (Fade Out): {}", command);
                process = subprocess::Popen(command);
                if (!process.close()) {
                    std::error_code ec;
                    std::filesystem::remove(path, ec);
                    if (ec) log::warn("Failed to remove old render file.");
                    else {
                        ec.clear();
                        std::filesystem::rename(path + "_temp" + extension, path, ec);
                        if (ec) log::warn("Failed to rename temp render file.");
                    }
                } else log::debug("Fade Out Error xD");
            }

            if (audioMode == AudioMode::Record) {
                command = fmt::format("\"{}\" -i \"fmodoutput.wav\" -acodec pcm_s16le -ar 44100 -ac 2 \"{}\"",
                    ffmpegPath, tempPathAudio
                );

                process = subprocess::Popen(command);  // Fix ffmpeg not reading it
                if (process.close()) {
                    Loader::get()->queueInMainThread([] {
                        FLAlertLayer::create("Error", "There was an error adding the song. ID: 140", "Ok")->show();
                    });
                    return;
                }
            }

            {

                std::string fadeInString;
                if ((fadeIn && audioMode == AudioMode::Song) || fadeInVideo) 
                    fadeInString = fmt::format(", afade=t=in:d={}", fadeInVideo ? std::to_string(fadeInTime) : "2");

                std::string fadeOutString;
                if ((fadeOut && audioMode == AudioMode::Song) || fadeOutVideo) 
                    fadeOutString = fmt::format(
                        ", afade=t=out:d={}:st={}", 
                        fadeOutVideo ? std::to_string(fadeOutTime) : "2",
                        fadeOutVideo ? fadeOutStart : totalTime - timeAfter - 3.5f
                    );

                std::filesystem::path file = audioMode == AudioMode::Song ? songFile : tempPathAudio;
                float offset = audioMode == AudioMode::Song ? songOffset : (isPlatformer ? 0.28f : 0.f);

                if (!extraAudioArgs.empty()) extraAudioArgs += " ";

                std::string volume = audioMode == AudioMode::Song ? fmt::format(",volume={:.2f}", musicVolume) : "";

                command = fmt::format(
                    "\"{}\" -y -ss {} -i \"{}\" -i \"{}\" -t {} -c:v copy {} -filter:a \"[1:a]adelay=0|0{}{}{}\" \"{}\"",
                    ffmpegPath,
                    offset,
                    file,
                    path,
                    totalTime,
                    extraAudioArgs,
                    fadeInString,
                    fadeOutString,
                    volume,
                    tempPath
                );

                log::info("Executing (Audio): {}", command);

                auto process = subprocess::Popen(command);
                if (process.close()) {
                    Loader::get()->queueInMainThread([] {
                        FLAlertLayer::create("Error", "There was an error adding the song. Wrong Audio Args.", "Ok")->show();
                    });
                    return;
                }
            }

            #endif 
        }

        std::error_code ec;
        std::filesystem::remove(Utils::widen(path), ec);
        if (ec) log::warn("Failed to remove old render file.");
        else {
            ec.clear();
            std::filesystem::rename(tempPath, Utils::widen(path), ec);
            if (ec) log::warn("Failed to rename temp render file.");
        }

        ec.clear();
        std::filesystem::remove(tempPathAudio, ec);
        if (ec) log::warn("Failed to remove temp audio file.");

        ec.clear();
        std::filesystem::remove("fmodoutput.wav", ec);
        if (ec) log::warn("Failed to remove fmod audio file.");

        Loader::get()->queueInMainThread([] {
            Notification::create("Render Saved With Audio", NotificationIcon::Success)->show();
        });
        
        }).detach();
}

void Renderer::stop(int frame) {
#ifdef GEODE_IS_IOS
    if (recording && iosZeroCopy) {
        if (void* last = iosGrabber.drain()) {
            std::lock_guard guard(lock);
            iosQueue.push_back({ {}, last, iosPendingRepeat });
        }
        iosSignal.notify_all();
    }
#endif
    renderedFrames.clear();
    finishFrame = Global::getCurrentFrame();
    pause = true;
    recording = false;
    timeAfter = 0.f;

    if (usingApi) audioMode = AudioMode::Off;

    if (PlayLayer* pl = PlayLayer::get()) {

        if (pl->m_isPaused && audioMode == AudioMode::Record) {
            if (PauseLayer* layer = Global::getPauseLayer()) {
                CCScene* scene = CCDirector::sharedDirector()->getRunningScene();
                if (RecordLayer* xdbot = scene->getChildByType<RecordLayer>(0))
                    xdbot->onClose(nullptr);
                
                layer->onResume(nullptr);
            }
        }
        else if (pl->m_levelEndAnimationStarted) {
            finishFrame = 0;
            levelFinished = true;
        }

    } else
        audioMode = AudioMode::Off;

    if (audioMode == AudioMode::Record) {
        recordingAudio = true;
        dontRecordAudio = true;
        Notification::create("Recording Audio...", NotificationIcon::Loading)->show();
    }

    pause = false;
    changeRes(true);
}

void Renderer::changeRes(bool og) {
    cocos2d::CCEGLView* view = cocos2d::CCEGLView::get();
    cocos2d::CCSize res = {0, 0};
    float scaleX = 1.f;
    float scaleY = 1.f;

    res = og ? ogRes : CCSize(320.f * (width / static_cast<float>(height)), 320.f);
    scaleX = og ? ogScaleX : (width / res.width);
    scaleY = og ? ogScaleY : (height / res.height);

    if (res == CCSize(0, 0) && !og) return changeRes(true);
       
    CCDirector::sharedDirector()->m_obWinSizeInPoints = res;
    view->setDesignResolutionSize(res.width, res.height, ResolutionPolicy::kResolutionExactFit);
    view->m_fScaleX = scaleX;
    view->m_fScaleY = scaleY;
}

void MyRenderTexture::begin() {
    if (Global::get().renderer.usingApi) {
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &old_fbo);

        texture = new CCTexture2D();
        {
#ifdef GEODE_IS_IOS
            std::vector<uint8_t> data(width * height * 4, 0);
            texture->initWithData(data.data(), kCCTexture2DPixelFormat_RGBA8888, width, height, CCSize(static_cast<float>(width), static_cast<float>(height)));
#else
            std::unique_ptr<char, void(*)(void*)> data(static_cast<char*>(malloc(width * height * 3)), free);
            memset(data.get(), 0, width * height * 3);
            texture->initWithData(data.get(), kCCTexture2DPixelFormat_RGB888, width, height, CCSize(static_cast<float>(width), static_cast<float>(height)));
#endif
        }

        glGetIntegerv(GL_RENDERBUFFER_BINDING, &old_rbo);

        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);

        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture->getName(), 0);

        texture->setAliasTexParameters();

        texture->autorelease();

        glBindRenderbuffer(GL_RENDERBUFFER, old_rbo);
        glBindFramebuffer(GL_FRAMEBUFFER, old_fbo);
#ifdef GEODE_IS_WINDOWS
    } else {
        glGetIntegerv(GL_FRAMEBUFFER_BINDING_EXT, &old_fbo);

        texture = new CCTexture2D();
        {
            auto data = malloc(width * height * 3);
            memset(data, 0, width * height * 3);
            texture->initWithData(data, kCCTexture2DPixelFormat_RGB888, width, height, CCSize(static_cast<float>(width), static_cast<float>(height)));
            free(data);
        }

        glGetIntegerv(GL_RENDERBUFFER_BINDING_EXT, &old_rbo);

        glGenFramebuffersEXT(1, &fbo);
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, fbo);

        glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture->getName(), 0);

        texture->setAliasTexParameters();

        texture->autorelease();

        glBindRenderbufferEXT(GL_RENDERBUFFER_EXT, old_rbo);
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, old_fbo);
    }
#else
    }
#endif
}

void MyRenderTexture::capture(std::mutex& lock, std::vector<uint8_t>& data, volatile bool& hasData) {
    CCDirector* director = CCDirector::sharedDirector();
    PlayLayer* pl = PlayLayer::get();

#ifdef GEODE_IS_IOS
    if (pl->m_debugDrawNode && pl->m_debugDrawNode->isVisible()) {
        pl->m_debugDrawNode->clear();
        pl->updateDebugDraw();
    }
#endif

    if (Global::get().renderer.usingApi) {
        glViewport(0, 0, width, height);
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &old_fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);

#ifdef GEODE_IS_IOS
        auto visitStart = std::chrono::steady_clock::now();
#endif
#ifdef GEODE_IS_IOS
        {
            auto& r = Global::get().renderer;
            if (!r.iosGrabberTried) {
                r.iosGrabberTried = true;
                r.iosZeroCopy = r.iosGrabber.init(width, height);
                if (!r.iosZeroCopy) log::warn("Zero-copy capture unavailable, using glReadPixels");
                glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            }
            if (r.iosZeroCopy) {
                auto t0 = std::chrono::steady_clock::now();
                bool ok = r.iosGrabber.begin();
                auto t1 = std::chrono::steady_clock::now();
                if (ok) pl->visit();
                auto t2 = std::chrono::steady_clock::now();
                if (ok) r.iosReady = r.iosGrabber.end();
                auto t3 = std::chrono::steady_clock::now();
                r.iosVisitTime += std::chrono::duration<double>(t2 - t1).count();
                r.iosReadTime += std::chrono::duration<double>((t1 - t0) + (t3 - t2)).count();

                glBindFramebuffer(GL_FRAMEBUFFER, old_fbo);
                director->setViewport();
                return;
            }
        }
#endif
        pl->visit();

        glPixelStorei(GL_PACK_ALIGNMENT, 1);
#ifdef GEODE_IS_IOS
        auto readStart = std::chrono::steady_clock::now();
        glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, data.data());
        auto readEnd = std::chrono::steady_clock::now();
        Global::get().renderer.iosVisitTime += std::chrono::duration<double>(readStart - visitStart).count();
        Global::get().renderer.iosReadTime += std::chrono::duration<double>(readEnd - readStart).count();
#else
        lock.lock();
        hasData = true;
        glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, data.data());
        lock.unlock();
#endif

        glBindFramebuffer(GL_FRAMEBUFFER, old_fbo);
        director->setViewport();
#ifdef GEODE_IS_WINDOWS
    } else {
        glViewport(-1, 1.0, width, height);
        glGetIntegerv(GL_FRAMEBUFFER_BINDING_EXT, &old_fbo);
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, fbo);

        pl->visit();

        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        lock.lock();
        hasData = true;
        glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, data.data());
        lock.unlock();

        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, old_fbo);
        director->setViewport();
    }
#else
    }
#endif
}

void Renderer::captureFrame() {
#ifdef GEODE_IS_IOS
    using clock = std::chrono::steady_clock;
    auto t0 = clock::now();
    {
        // Hàng đợi đầy thì chờ bộ mã hóa: không bỏ khung, bộ nhớ không tăng mãi
        std::unique_lock guard(lock);
        iosSignal.wait(guard, [this] { return iosQueue.size() < 3; });
        if (!iosFree.empty()) {
            currentFrame = std::move(iosFree.back());
            iosFree.pop_back();
        }
    }
    currentFrame.resize(width * height * 4);
    auto t1 = clock::now();
    renderer.capture(lock, currentFrame, frameHasData);
    auto t2 = clock::now();
    {
        std::lock_guard guard(lock);
        if (!iosZeroCopy)
            iosQueue.push_back({ std::move(currentFrame), nullptr, iosRepeat });
        else {
            // Buffer trả về là của khung trước, đi với số lần lặp của khung trước
            if (iosReady) iosQueue.push_back({ {}, iosReady, iosPendingRepeat });
            iosReady = nullptr;
            iosPendingRepeat = iosRepeat;
        }
        frameHasData = false;
    }
    iosSignal.notify_all();
    iosWaitTime += std::chrono::duration<double>(t1 - t0).count();
    iosCaptureTime += std::chrono::duration<double>(t2 - t1).count();
    return;
#endif
    while (frameHasData) {}
    renderer.capture(lock, currentFrame, frameHasData);
}
int wa = 0;
void Renderer::handleRecording(PlayLayer* pl, int frame) {
    if (!pl) stop(frame);
    isPlatformer = pl->m_levelSettings->m_platformerMode;
    if (dontRender || pl->m_player1->m_isDead) return;

    auto& g = Global::get();
    if (renderedFrames.contains(frame) && frame > 10)
        return;

    renderedFrames.insert(frame);

    if (!pl->m_hasCompletedLevel || timeAfter < stopAfter) {

        float dt = 1.f / static_cast<double>(fps);
        if (pl->m_hasCompletedLevel) {
#ifdef GEODE_IS_IOS
            timeAfter += 1.f / Global::getTPS();
            stopAfter = std::min(stopAfter, 1.f);
#else
            timeAfter += dt;
#endif
            levelFinished = true;
        }

        float time = pl->m_gameState.m_levelTime + extra_t - lastFrame_t;
        if (time >= dt) {
            extra_t = time - dt;
            lastFrame_t = pl->m_gameState.m_levelTime;

            int correctMusicTime = static_cast<int>((frame / static_cast<float>(Global::getTPS()) + pl->m_levelSettings->m_songOffset) * 1000);
            correctMusicTime += fmod->m_musicOffset;

            if (fmod->getMusicTimeMS(0) - correctMusicTime >= 110)
                fmod->setMusicTimeMS(correctMusicTime, true, 0);

#ifdef GEODE_IS_IOS
            {
                double now = pl->m_gameState.m_levelTime;
                double step = now - iosLastTime;
                if (iosLastTime < 0.0 || step <= 0.0 || step > 1.0) step = 1.0 / fps;
                iosLastTime = now;
                iosVideoTime += step;

                int64_t target = static_cast<int64_t>(iosVideoTime * fps + 0.5);
                if (target <= iosFrameCount) return;

                while (frameHasData) {}
                iosRepeat = static_cast<int>(target - iosFrameCount);
                iosFrameCount = target;
            }
#endif
            captureFrame();
        }
    }
    else stop(frame);
}

bool Renderer::tryPause() {
    if (!recordingAudio) return true;

    pauseAttempts++;

    if (pauseAttempts > 5) {
        pauseAttempts = 0;
        stopAudio();
        return true;
    }

    return false;
}

void Renderer::startAudio(PlayLayer* pl) {
    EndLevelLayer* endLevelLayer = pl->getChildByType<EndLevelLayer>(0);
    if (dontRecordAudio) return;

    if (pl->m_levelEndAnimationStarted && endLevelLayer != nullptr) {
        CCKeyboardDispatcher::get()->dispatchKeyboardMSG(enumKeyCodes::KEY_Space, true, false, 0.0);
        CCKeyboardDispatcher::get()->dispatchKeyboardMSG(enumKeyCodes::KEY_Space, false, false, 0.0);
    }
    else if (!pl->m_levelEndAnimationStarted) {

        if (!pl->m_isPaused)
            pl->pauseGame(false);

        if (Global::get().state != state::playing)
            Macro::togglePlaying();

        Global::get().restart = true;

        if (PauseLayer* layer = Global::getPauseLayer())
            layer->onResume(nullptr);

        auto fmod = FMODAudioEngine::sharedEngine();
        fmod->m_globalChannel->getVolume(&ogSFXVol);
        fmod->m_backgroundMusicChannel->getVolume(&ogMusicVol);

        FMODAudioEngine::sharedEngine()->m_system->setOutput(FMOD_OUTPUTTYPE_WAVWRITER);
        startedAudio = true;
        pauseAttempts = 0;
        if (CCNode* lbl = pl->getChildByID("recording-audio-label"_spr))
            lbl->setVisible(true);
    }
}

void Renderer::stopAudio() {
    FMODAudioEngine::sharedEngine()->m_system->setOutput(FMOD_OUTPUTTYPE_AUTODETECT);
    auto fmod = FMODAudioEngine::sharedEngine();
	fmod->m_globalChannel->setVolume(ogSFXVol);
	fmod->m_backgroundMusicChannel->setVolume(ogMusicVol);

    recordingAudio = false;
    if (PlayLayer* pl = PlayLayer::get())
        if (CCNode* lbl = pl->getChildByID("recording-audio-label"_spr))
                lbl->setVisible(false);
}

void Renderer::handleAudioRecording(PlayLayer* pl, int frame) {
    auto& g = Global::get();
    
	fmod->m_globalChannel->setVolume(SFXVolume);
	fmod->m_backgroundMusicChannel->setVolume(musicVolume);

    if (!pl) {
        g.renderer.stopAudio();
        return;
    }

    if (finishFrame != 0 && frame >= finishFrame) {
        g.renderer.stopAudio();
        return;
    }

    if (!pl->m_hasCompletedLevel || timeAfter < stopAfter) {
        float dt = 1.f / static_cast<double>(fps);
        if (pl->m_hasCompletedLevel)
            timeAfter += dt;
    }
    else
        g.renderer.stopAudio();
}
