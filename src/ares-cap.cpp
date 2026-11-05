// ares-cap: headless capture frontend for ares (Silicon Forge).
// Loads a Master System / Mega Drive / Mega 32X ROM, runs N frames with no window,
// and writes the emulator's own video (raw BGRA frames) and audio (s16le stereo 48 kHz)
// to files, driving the joypad from a script. ffmpeg muxes afterwards.
//
//   ares-cap --rom game.bin [--system "Mega Drive"] --frames 3600 --out capture
//            [--input script.txt] [--fps-out] [--region NTSC-U]
//
// Debugging (Mega Drive / 32X):
//   --no-video                    no ffmpeg, no video file (faster; frames still counted)
//   --save-state <frame> <file>   write the machine's state once <frame> frames are done (the
//                                 message gives the frame it is at: give that to --load-state)
//   --load-state <file> <frame>   start from that state, counting frames from <frame>
//                                 (the script's events up to <frame> are applied first)
//   --trace-68k <frame>           from <frame> on, the 68000's instructions (ares's tracer)
//                                 into a ring of --trace-lines lines (default 300000),
//                                 written to <out>_68k.txt at the end
//   --trace-stop <lo>-<hi>        (hex) the ring stops 256 lines after an instruction there
//   --dump <memory> <file>        at the end, a debugger memory by name ("CPU RAM", ...)
//
// Input script: one event per line:  <frame> <port 1|2> <button> <0|1>
//   buttons: up down left right a b c x y z mode start   (Mega Drive / 32X)
//            up down left right 1 2 pause                 (Master System; pause is the console button)
//
// Output: <out>.bgra (raw frames, fixed canvas = first frame), <out>.pcm (s16le 2ch 48000),
//         <out>.json (canvas size, frame count, frame rate, audio sample count)

#include <ares/ares.hpp>
#include <mia/mia.hpp>
#include <nall/instance.hpp>
#include <nall/main.hpp>
#include <cstdio>
#include <cmath>

using namespace nall;

namespace ares::MegaDrive { auto load(Node::System& node, string name) -> bool; }
namespace ares::MasterSystem { auto load(Node::System& node, string name) -> bool; }

namespace {

struct ButtonState {
  u32 port;        // 0 or 1
  string name;     // lowercase
  bool pressed;
};

struct Capture : ares::Platform {
  // configuration
  string romLocation;
  string systemName;
  string outBase;
  string regionPrefer = "NTSC-U";
  u64 framesWanted = 0;
  bool verbose = false;

  // state
  ares::Node::System root;
  shared_pointer<mia::Pak> system;
  shared_pointer<mia::Pak> game;
  vector<ares::Node::Audio::Stream> streams;
  vector<ares::Node::Video::Screen> screens;
  file_buffer videoFile;
  file_buffer audioFile;
  u64 framesDone = 0;
  u64 audioSamples = 0;   // stereo frames written
  u32 canvasWidth = 0, canvasHeight = 0;
  vector<u32> canvas;
  u32 lastWidth = 0, lastHeight = 0;
  u32 resizeWarnings = 0;
  static constexpr f64 audioFrequency = 48000.0;

  // input: events sorted by frame, applied as frames advance
  struct Event { u64 frame; u32 port; string button; bool pressed; };
  vector<Event> events;
  u64 nextEvent = 0;
  // current pressed buttons, per port
  map<string, bool> held[2];

  // debugging
  bool noVideo = false;
  u64 saveFrame = 0; string saveFile;
  string loadFile;
  u64 traceFrom = ~0ull; u32 traceLines = 300000;
  u32 stopLo = 1, stopHi = 0; s32 stopAfter = -1;
  vector<string> ring; u64 ringNext = 0; bool traceOn = false;
  vector<string> dumps;   // name, file, name, file...

  auto log(ares::Node::Debugger::Tracer::Tracer node, string_view message) -> void override {
    if(!traceOn || stopAfter == 0) return;
    string line = message;
    if(stopAfter < 0 && stopLo <= stopHi) {
      auto f = line.split("  ", 2L);
      if(f.size() > 1) {
        u32 a = f[1].strip().hex();
        if(a >= stopLo && a <= stopHi) stopAfter = 256;
      }
    } else if(stopAfter > 0) {
      stopAfter--;
    }
    if(ring.size() < traceLines) ring.append(line);
    else ring[ringNext % traceLines] = line;
    ringNext++;
  }

  auto traceStart() -> void {
    for(auto& t : root->find<ares::Node::Debugger::Tracer::Instruction>()) {
      if(t->component() == "CPU") { t->setFile(true); traceOn = true; }
    }
    print("trace: 68000 from frame ", framesDone, traceOn ? "" : " (no tracer found)", "\n");
  }

  auto traceWrite() -> void {
    if(!traceOn) return;
    file_buffer f;
    if(!f.open({outBase, "_68k.txt"}, file::mode::write)) return;
    u64 n = min<u64>(ringNext, traceLines);
    for(u64 i : range(n)) {
      auto& line = ring[(ringNext - n + i) % traceLines];
      f.write({line.data(), line.size()});
      f.write({(const u8*)"\n", 1});
    }
    print("trace: ", n, " lines to ", outBase, "_68k.txt\n");
  }

  auto stateSave(string location) -> void {
    if(auto state = root->serialize()) {
      file::write(location, {state.data(), state.size()});
      print("state: saved at frame ", framesDone, " to ", location, "\n");
    } else print("error: no state\n");
  }

  auto stateLoad(string location) -> bool {
    auto memory = file::read(location);
    if(!memory) return print("error: cannot read state\n"), false;
    serializer state{memory.data(), (u32)memory.size()};
    if(!root->unserialize(state)) return print("error: state not loaded\n"), false;
    print("state: loaded ", location, ", frame ", framesDone, "\n");
    return true;
  }

  auto dumpMemories() -> void {
    for(u32 i = 0; i + 1 < dumps.size(); i += 2) {
      bool found = false;
      for(auto& m : root->find<ares::Node::Debugger::Memory>()) {
        if(m->name() != dumps[i]) continue;
        vector<u8> data;
        for(u32 a : range(m->size())) data.append(m->read(a));
        file::write(dumps[i + 1], {data.data(), data.size()});
        print("dump: ", dumps[i], " (", m->size(), " bytes) to ", dumps[i + 1], "\n");
        found = true;
        break;
      }
      if(!found) print("dump: no memory named ", dumps[i], "\n");
    }
  }

  // ---- Platform ----
  auto attach(ares::Node::Object node) -> void override {
    if(auto screen = node->cast<ares::Node::Video::Screen>()) {
      screens = root->find<ares::Node::Video::Screen>();
    }
    if(auto stream = node->cast<ares::Node::Audio::Stream>()) {
      streams = root->find<ares::Node::Audio::Stream>();
      stream->setResamplerFrequency(audioFrequency);
    }
  }

  auto detach(ares::Node::Object node) -> void override {
    if(auto screen = node->cast<ares::Node::Video::Screen>()) {
      screens = root->find<ares::Node::Video::Screen>();
      screens.removeByValue(screen);
    }
    if(auto stream = node->cast<ares::Node::Audio::Stream>()) {
      streams = root->find<ares::Node::Audio::Stream>();
      streams.removeByValue(stream);
    }
  }

  auto pak(ares::Node::Object node) -> shared_pointer<vfs::directory> override {
    if(node->name() == "Mega Drive") return system->pak;
    if(node->name() == "Mega Drive Cartridge") return game->pak;
    if(node->name() == "Master System") return system->pak;
    if(node->name() == "Master System Cartridge") return game->pak;
    return {};
  }

  auto video(ares::Node::Video::Screen node, const u32* data, u32 pitch, u32 width, u32 height) -> void override {
    if(framesDone >= framesWanted) return;
    pitch >>= 2;
    // the core may render at a multiple of the visible resolution (Mega Drive: 1280x448 for 320x224)
    u32 outW = max(1u, (u32)round(width  * node->scaleX()));
    u32 outH = max(1u, (u32)round(height * node->scaleY()));
    if(canvasWidth == 0) {
      canvasWidth = outW; canvasHeight = outH;
      canvas.resize(canvasWidth * canvasHeight);
      print("canvas: ", canvasWidth, "x", canvasHeight, " (core ", width, "x", height, ")\n");
      if(!noVideo && !openEncoder()) { print("error: cannot start ffmpeg\n"); exit(1); }
    }
    if(outW != canvasWidth || outH != canvasHeight) {
      if(resizeWarnings++ < 3) print("warning: frame ", framesDone, " is ", outW, "x", outH, ", fitting to canvas\n");
    }
    // nearest-neighbour sample of the core frame into the fixed canvas
    for(u32 y : range(canvasHeight)) {
      u32 sy = (u64)y * height / canvasHeight;
      const u32* src = data + sy * pitch;
      u32* dst = canvas.data() + y * canvasWidth;
      for(u32 x : range(canvasWidth)) {
        u32 sx = (u64)x * width / canvasWidth;
        dst[x] = src[sx] | 0xff000000;
      }
    }
    if(encoder) fwrite(canvas.data(), sizeof(u32), canvas.size(), encoder);
    framesDone++;
    lastWidth = width; lastHeight = height;
    applyEvents();
  }

  FILE* encoder = nullptr;
  auto openEncoder() -> bool {
    string cmd = {"ffmpeg -v error -y -f rawvideo -pix_fmt bgra -s ", canvasWidth, "x", canvasHeight,
                  " -r 60 -i pipe:0 -c:v libx264 -preset fast -crf 8 -pix_fmt yuv444p -an \"", outBase, "_video.mp4\""};
#if defined(_WIN32)
    encoder = _popen(cmd, "wb");   // binary mode: no CRLF translation on the pipe
#else
    encoder = popen(cmd, "w");
#endif
    return encoder != nullptr;
  }

  auto audio(ares::Node::Audio::Stream node) -> void override {
    if(!streams) return;
    while(true) {
      for(auto& stream : streams) {
        if(!stream->pending()) return;
      }
      f64 samples[2] = {0.0, 0.0};
      for(auto& stream : streams) {
        f64 buffer[2];
        u32 channels = stream->read(buffer);
        if(channels == 1) { samples[0] += buffer[0]; samples[1] += buffer[0]; }
        else { samples[0] += buffer[0]; samples[1] += buffer[1]; }
      }
      s16 out[2];
      for(u32 c : range(2)) {
        f64 v = max(-1.0, min(+1.0, samples[c]));
        out[c] = (s16)(v * 32767.0);
      }
      if(framesDone < framesWanted) {
        audioFile.write({(const u8*)out, sizeof(out)});
        audioSamples++;
      }
    }
  }

  auto input(ares::Node::Input::Input node) -> void override {
    auto device = ares::Node::parent(node);
    if(!device) return;
    auto port = ares::Node::parent(device);
    if(!port) return;
    u32 index = 0;
    auto portName = port->name();
    if(portName == "Controller Port 2") index = 1;
    else if(portName == "Controller Port 1") index = 0;
    else if(portName == "Master System") index = 0;   // console "Pause" button
    else return;
    auto key = node->name().downcase();
    if(auto button = node->cast<ares::Node::Input::Button>()) {
      bool v = false;
      if(auto f = held[index].find(key)) v = *f;
      button->setValue(v);
    }
  }

  // ---- input script ----
  auto applyEvents() -> void {
    while(nextEvent < events.size() && events[nextEvent].frame <= framesDone) {
      auto& e = events[nextEvent++];
      held[e.port].insert(e.button, e.pressed);
      if(verbose) print("frame ", framesDone, ": port ", e.port + 1, " ", e.button, e.pressed ? " down" : " up", "\n");
    }
  }

  auto loadScript(string location) -> bool {
    auto text = string::read(location);
    if(!text) return false;
    for(auto& line : text.split("\n")) {
      auto l = line.strip();
      if(!l || l.beginsWith("#")) continue;
      auto p = l.split(" ").strip();
      p.removeByValue("");
      if(p.size() < 4) continue;
      Event e;
      e.frame = p[0].natural();
      e.port = max(1u, (u32)p[1].natural()) - 1;
      if(e.port > 1) e.port = 1;
      e.button = p[2].downcase();
      e.pressed = p[3].natural() != 0;
      events.append(e);
    }
    events.sort([](auto& a, auto& b) { return a.frame < b.frame; });
    return true;
  }

  // ---- loading ----
  auto guessSystem() -> string {
    auto ext = Location::suffix(romLocation).trimLeft(".", 1L).downcase();
    if(ext == "zip") {
      auto id = mia::identify(romLocation);
      if(id) return id;
    }
    if(ext == "32x") return "Mega 32X";
    if(ext == "sms") return "Master System";
    if(ext == "md" || ext == "bin" || ext == "gen" || ext == "smd") return "Mega Drive";
    return "Mega Drive";
  }

  auto region() -> string {
    if(game && game->pak) {
      if(auto regions = game->pak->attribute("region").split(",").strip()) {
        if(regions.find(regionPrefer)) return regionPrefer;
        if(regionPrefer == "NTSC-U" && regions.find("NTSC")) return "NTSC";
        if(regionPrefer == "NTSC-J" && regions.find("NTSC")) return "NTSC";
        if(regions.first()) return regions.first();
      }
    }
    return regionPrefer;
  }

  auto load() -> bool {
    if(!systemName) systemName = guessSystem();
    print("system: ", systemName, "\n");

    if(systemName == "Mega 32X") {
      game = mia::Medium::create("Mega 32X");
      if(!game->load(romLocation)) return print("error: could not load ROM as Mega 32X\n"), false;
      auto reg = region();
      system = mia::System::create("Mega 32X");
      if(!system->load()) return print("error: 32X system pak\n"), false;
      if(!ares::MegaDrive::load(root, {"[Sega] Mega 32X (", reg, ")"})) return print("error: core load\n"), false;
      connect("Cartridge Slot", {});
      connect("Controller Port 1", "Fighting Pad");
      connect("Controller Port 2", "Fighting Pad");
    } else if(systemName == "Mega Drive") {
      game = mia::Medium::create("Mega Drive");
      if(!game->load(romLocation)) return print("error: could not load ROM as Mega Drive\n"), false;
      auto reg = region();
      system = mia::System::create("Mega Drive");
      if(!system->load()) return print("error: MD system pak\n"), false;
      if(!ares::MegaDrive::load(root, {"[Sega] Mega Drive (", reg, ")"})) return print("error: core load\n"), false;
      connect("Cartridge Slot", {});
      connect("Controller Port 1", "Fighting Pad");
      connect("Controller Port 2", "Fighting Pad");
    } else if(systemName == "Master System") {
      game = mia::Medium::create("Master System");
      if(!game->load(romLocation)) return print("error: could not load ROM as Master System\n"), false;
      auto reg = region();
      system = mia::System::create("Master System");
      if(!system->load()) return print("error: SMS system pak\n"), false;
      if(!ares::MasterSystem::load(root, {"[Sega] Master System (", reg, ")"})) return print("error: core load\n"), false;
      connect("Cartridge Slot", {});
      connect("Controller Port 1", "Gamepad");
      connect("Controller Port 2", "Gamepad");
      connect("Expansion Port", "FM Sound Unit");
    } else {
      print("error: unsupported system '", systemName, "'\n");
      return false;
    }

    print("title: ", game->pak->attribute("title"), "  region: ", region(), "\n");
    setBoolean("Color Emulation", true);
    setBoolean("Interframe Blending", false);
    setOverscan(false);
    root->power();
    return true;
  }

  auto connect(string portName, string deviceName) -> void {
    if(auto port = root->find<ares::Node::Port>(portName)) {
      if(deviceName) port->allocate(deviceName); else port->allocate();
      port->connect();
    }
  }

  auto setBoolean(const string& name, bool value) -> void {
    if(auto node = root->scan<ares::Node::Setting::Boolean>(name)) {
      node->setValue(value);
      node->modify(value);
    }
  }

  auto setOverscan(bool value) -> void {
    if(auto screen = root->scan<ares::Node::Video::Screen>("Screen")) {
      if(auto overscan = screen->find<ares::Node::Setting::Boolean>("Overscan")) overscan->setValue(value);
    }
  }

  auto run() -> int {
    if(!audioFile.open({outBase, ".pcm"}, file::mode::write)) return print("error: cannot write audio\n"), 1;
    auto t0 = chrono::millisecond();
    u64 lastReport = framesDone;
    if(loadFile) {
      if(!stateLoad(loadFile)) return 1;
      applyEvents();
    }
    while(framesDone < framesWanted) {
      if(!traceOn && framesDone >= traceFrom) traceStart();
      if(saveFile && framesDone == saveFrame) { stateSave(saveFile); saveFile = ""; }
      root->run();
      if(framesDone - lastReport >= 600) {
        lastReport = framesDone;
        auto dt = (chrono::millisecond() - t0) / 1000.0;
        print("  ", framesDone, "/", framesWanted, " frames  (", (u32)(framesDone / max(0.001, dt)), " fps)\n");
      }
    }
    if(encoder) {
      fflush(encoder);
#if defined(_WIN32)
      _pclose(encoder);
#else
      pclose(encoder);
#endif
      encoder = nullptr;
    }
    audioFile.close();
    traceWrite();
    dumpMemories();
    f64 seconds = (chrono::millisecond() - t0) / 1000.0;
    // frame rate: derive from audio/video ratio (exact for the core's own clock)
    f64 fps = audioSamples ? (f64)framesDone * audioFrequency / (f64)audioSamples : 60.0;
    string json = {"{\n",
      "  \"width\": ", canvasWidth, ",\n",
      "  \"height\": ", canvasHeight, ",\n",
      "  \"frames\": ", framesDone, ",\n",
      "  \"audio_samples\": ", audioSamples, ",\n",
      "  \"audio_rate\": 48000,\n",
      "  \"fps\": ", fps, ",\n",
      "  \"system\": \"", systemName, "\",\n",
      "  \"title\": \"", game->pak->attribute("title").replace("\"", "'"), "\",\n",
      "  \"wall_seconds\": ", seconds, "\n}\n"};
    file::write({outBase, ".json"}, json);
    print("done: ", framesDone, " frames, ", audioSamples, " audio frames, fps=", fps, ", ", seconds, " s wall\n");
    root->unload();
    return 0;
  }
};

}


auto nall::main(Arguments arguments) -> void {
  Capture cap;
  ares::platform = &cap;
  string inputScript;
  string frames;
  mia::setHomeLocation([] { return string{Path::userData(), "ares-cap/"}; });

  for(u32 i = 0; i < arguments.size(); i++) {
    auto a = arguments[i];
    auto next = [&]() -> string { return i + 1 < arguments.size() ? arguments[++i] : string{}; };
    if(a == "--rom") cap.romLocation = next();
    else if(a == "--system") cap.systemName = next();
    else if(a == "--frames") frames = next();
    else if(a == "--out") cap.outBase = next();
    else if(a == "--input") inputScript = next();
    else if(a == "--region") cap.regionPrefer = next();
    else if(a == "--verbose") cap.verbose = true;
    else if(a == "--no-video") cap.noVideo = true;
    else if(a == "--save-state") { cap.saveFrame = next().natural(); cap.saveFile = next(); }
    else if(a == "--load-state") { cap.loadFile = next(); cap.framesDone = next().natural(); }
    else if(a == "--trace-68k") cap.traceFrom = next().natural();
    else if(a == "--trace-lines") cap.traceLines = next().natural();
    else if(a == "--trace-stop") { auto r = next().split("-"); if(r.size() == 2) { cap.stopLo = r[0].hex(); cap.stopHi = r[1].hex(); } }
    else if(a == "--dump") { cap.dumps.append(next()); cap.dumps.append(next()); }
    else if(a == "--help") { print("see header of ares-cap.cpp\n"); return; }
  }
  if(!cap.romLocation || !frames || !cap.outBase) {
    print("usage: ares-cap --rom <file> --frames <n> --out <base> [--system <name>] [--input <script>] [--region NTSC-U|NTSC-J|PAL]\n");
    return;
  }
  cap.framesWanted = frames.natural();
  if(inputScript && !cap.loadScript(inputScript)) { print("error: cannot read input script\n"); return; }
  if(!cap.load()) return;
  cap.run();
}
