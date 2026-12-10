#include <cassert>
#include <cstdio>
#include <cstdint>
#include <initializer_list>
#include "app.h"
#include "config.h"
#include "input.h"
using namespace keychain;

static void press(App& app, uint32_t now, uint32_t duration = 100) {
  app.buttonDown(now);
  app.buttonRelease(duration, now + duration);
}
static void timerPage(App& app, uint32_t now) {
  press(app, now);
  press(app, now + 200);
  assert(app.screen() == Screen::Timer);
}
static void testButtonPriority() {
  assert(App::classifyButton(999) == ButtonAction::Short);
  assert(App::classifyButton(1000) == ButtonAction::Hold);
  assert(App::classifyButton(2999) == ButtonAction::Hold);
  assert(App::classifyButton(3000) == ButtonAction::Home);
  App app; app.begin(0); app.wake(60); timerPage(app, 100);
  press(app, 1000, 3000);
  assert(app.screen() == Screen::Pet && !app.running());
}
static void testTimerLifecycle() {
  App app; app.begin(0); app.wake(60); timerPage(app, 100);
  assert(app.presetMinutes() == 1);
  app.touch(600); assert(app.presetMinutes() == 3);
  app.touch(700); assert(app.presetMinutes() == 5);
  app.touch(800); assert(app.presetMinutes() == 1);
  press(app, 1000, 1000); // Starts at t=2000.
  assert(app.running() && app.remainingSeconds(2000) == 60);
  assert(app.remainingSeconds(2001) == 60);
  assert(app.remainingSeconds(3000) == 59);
  app.touch(4000); assert(app.presetMinutes() == 1 && app.running());
  press(app, 5000, 3000); // Home keeps timer running.
  assert(app.screen() == Screen::Pet && app.running());
  app.tick(61999); assert(app.running());
  app.tick(62000);
  assert(!app.running() && app.finished() && app.displayOn());
  assert(app.screen() == Screen::Timer && app.remainingSeconds(62000) == 0);
  app.touch(62010); assert(!app.finished() && app.presetMinutes() == 1);
  press(app, 63000, 1000); assert(app.running());
  press(app, 65000, 1000); assert(!app.running() && !app.finished());
}
static void testSleepWakeConsumption() {
  App app; app.begin(0); app.wake(60);
  app.tick(15060); assert(!app.dimmed() && app.displayOn());
  app.tick(30059); assert(!app.dimmed() && app.displayOn());
  app.tick(30060); assert(!app.displayOn());
  app.touch(30100); assert(app.displayOn() && app.mood() == 0);
  app.touch(30200); assert(app.mood() == 1);
  app.tick(60200); assert(!app.displayOn());
  press(app, 60300); assert(app.displayOn() && app.screen() == Screen::Pet);
  press(app, 60700); assert(app.screen() == Screen::Uptime);
  app.touch(61000); assert(app.screen() == Screen::Pet && app.mood() == 2);
}
static void testTimerWakesDisplay() {
  App app; app.begin(0); app.wake(60); timerPage(app, 100); press(app, 1000, 1000);
  app.tick(32000); assert(!app.displayOn() && app.running());
  app.tick(62000); assert(app.finished() && app.displayOn() && !app.dimmed());
}
static void testWraparound() {
  const uint32_t base = UINT32_MAX - 3000;
  App app; app.begin(base); app.wake(base + 60); timerPage(app, base + 100);
  press(app, base + 1000, 1000);
  const uint32_t started = base + 2000;
  app.tick(started + 59000); assert(app.running());
  assert(app.remainingSeconds(started + 59000) == 1);
  app.tick(started + 60000); assert(app.finished() && app.displayOn());
}
static void testDebounceAndStartup() {
  DebouncedInput input(40);
  assert(!input.update(true, 1000).pressed); // Finger already present at boot.
  assert(!input.update(true, 1100).pressed);
  input.update(false, 1200); input.update(false, 1240); // Arm after release.
  input.update(true, 1300); input.update(false, 1310);
  input.update(true, 1320); assert(!input.update(true, 1359).pressed);
  assert(input.update(true, 1360).pressed);
  assert(!input.update(true, 5000).pressed); // Held touch never repeats.
  input.update(false, 5100);
  auto release = input.update(false, 5140);
  assert(release.released && release.heldMs == 3780);
  assert(!input.update(false, 5200).released);
  DebouncedInput wrap(40);
  wrap.update(false, UINT32_MAX - 100);
  wrap.update(false, UINT32_MAX - 60);
  wrap.update(true, UINT32_MAX - 10);
  assert(wrap.update(true, 30).pressed);
}
static void previous(App& app, uint32_t now, uint32_t held = 100) {
  app.previousDown(now);
  assert(app.previousRelease(held, now + held));
}
static void testBluetoothPage() {
  App app; app.begin(0);
  previous(app, 100); assert(app.screen()==Screen::Bluetooth);
  assert(app.takeBluetoothAction()==BluetoothAction::None);
  press(app, 300, 1000); assert(app.takeBluetoothAction()==BluetoothAction::Pair);
  assert(app.screen()==Screen::Bluetooth);
  app.touch(1500); assert(app.takeBluetoothAction()==BluetoothAction::Photo);
  assert(app.takeBluetoothAction()==BluetoothAction::None);
  // A wake touch is consumed and never sends a photo.
  app.tick(31600); assert(!app.displayOn());
  app.touch(31700); assert(app.displayOn() && app.takeBluetoothAction()==BluetoothAction::None);
  // Short press on the last page wraps to the first page.
  press(app, 31900); assert(app.screen()==Screen::Pet);
  // BLE events wake and open the page, but never interrupt a game.
  app.tick(70000); assert(!app.displayOn());
  app.showBluetooth(70100); assert(app.displayOn() && app.screen()==Screen::Bluetooth);
  App game; game.begin(0); for(int i=0;i<6;++i)press(game,100+i*200);
  assert(game.screen()==Screen::Snake);
  game.showBluetooth(2000); assert(game.screen()==Screen::Snake);
  // Games sleep after 30 s untouched like every other page.
  press(game, 2200, 2000); assert(game.snake().state()==Snake::State::Playing);
  game.tick(34199); assert(game.displayOn());
  game.tick(34200); assert(!game.displayOn());
}
static void testPageNavigation() {
  App app; app.begin(0);
  const Screen pages[] = {Screen::Pet, Screen::Uptime, Screen::Timer,
      Screen::Clock, Screen::Weather, Screen::Game, Screen::Snake, Screen::Bluetooth};
  uint32_t now = 100;
  for (int i=0;i<16;++i) {
    assert(app.screen()==pages[i%8]);
    press(app,now);now+=200;
  }
  for (int i=0;i<16;++i) {
    assert(app.screen()==pages[(16-i)%8]);
    previous(app,now);now+=200;
  }
  // Sleep consumes the complete first gesture rather than changing pages.
  app.tick(now+30000);assert(!app.displayOn());
  previous(app,now+30100);assert(app.screen()==Screen::Pet && app.displayOn());
  previous(app,now+30300);assert(app.screen()==Screen::Bluetooth);
  previous(app,now+30500);assert(app.screen()==Screen::Snake);
  // Both games exit at 2 seconds; holds in a game never delegate to pairing.
  for (bool snake : {false,true}) {
    App game; game.begin(0);
    for(int i=0;i<(snake?6:5);++i)press(game,100+i*200);
    const Screen original=game.screen();
    previous(game,2000,1999);assert(game.screen()==original);
    previous(game,4100,2000);assert(game.screen()==Screen::Pet);
    // Outside games, a 3-second gesture remains available for BLE pairing.
    game.previousDown(6200);assert(!game.previousRelease(3000,9200));
  }
  App timer; timer.begin(0);press(timer,100);press(timer,300);
  press(timer,1000,1000);assert(timer.running());
  timer.previousDown(61000);timer.tick(62000);assert(timer.finished());
  assert(timer.previousRelease(2000,63000));assert(!timer.finished() && !timer.running());
  // Holding in a game cannot dismiss a timer that interrupts that gesture.
  App interrupted;interrupted.begin(0);press(interrupted,100);press(interrupted,300);
  press(interrupted,1000,1000);press(interrupted,2100);press(interrupted,2300);press(interrupted,2500);
  interrupted.previousDown(61000);interrupted.tick(62000);
  assert(interrupted.previousRelease(10000,71000));assert(interrupted.finished());
}
int main() {
  testButtonPriority(); testTimerLifecycle(); testSleepWakeConsumption();
  testTimerWakesDisplay(); testWraparound(); testDebounceAndStartup();
  testPageNavigation();
  testBluetoothPage();
  puts("PASS: 6 logic groups (timer, hold priority, sleep/wake, touch debounce, millis wraparound)");
}
