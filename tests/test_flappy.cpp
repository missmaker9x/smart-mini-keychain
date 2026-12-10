#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include "flappy.h"
#include "app.h"
using namespace keychain;

static void press(App& app, uint32_t now, uint32_t held = 100) {
  app.buttonDown(now);
  app.buttonRelease(held, now + held);
}
static void enter(App& app, uint32_t now) {
  for (int i = 0; i < 5; ++i) press(app, now + i * 200);
  assert(app.screen() == Screen::Game);
  assert(app.game().state() == Flappy::State::Ready);
}
static void lifecycle() {
  Flappy g;g.reset(100);
  g.tick(1000);assert(g.state()==Flappy::State::Ready && g.birdY()==29);
  g.flap(1000);assert(g.state()==Flappy::State::Playing);
  g.tick(1040);assert(g.birdY()<29);
  for (uint32_t t=1080;t<6000;t+=40) g.tick(t);
  assert(g.state()==Flappy::State::Over);
  const float y=g.birdY();g.tick(6040);assert(g.birdY()==y);
  g.flap(6080);assert(g.state()==Flappy::State::Playing && g.score()==0);
  for(uint32_t t=6120;t<9000 && g.state()==Flappy::State::Playing;t+=40){g.flap(t);g.tick(t);}
  assert(g.state()==Flappy::State::Over && g.birdY()<Flappy::kTop);
}
static void timing() {
  Flappy a,b;a.reset(0);b.reset(0);a.flap(0);b.flap(0);
  for(uint32_t t=10;t<=160;t+=10)a.tick(t);
  for(uint32_t t=40;t<=160;t+=40)b.tick(t);
  assert(a.birdY()==b.birdY() && a.pipe(0).x==b.pipe(0).x);
  const float y=a.birdY(),x=a.pipe(0).x;
  a.tick(20000,true);assert(a.birdY()==y && a.pipe(0).x==x);
  a.tick(20040);assert(a.birdY()!=y);
  const float after=a.birdY();a.tick(25000);assert(a.birdY()==after);
  Flappy wrap;wrap.reset(UINT32_MAX-20);wrap.flap(UINT32_MAX-20);
  wrap.tick(19);assert(wrap.birdY()<29);
}
static void scoring() {
  Flappy g;g.reset(0);g.flap(0);
  uint32_t t=40;
  for(;t<200000 && g.score()<30;t+=40){
    auto target=g.pipe(0);
    if(target.x+Flappy::kPipeW+2<Flappy::kBirdX)target=g.pipe(1);
    if(g.pipe(1).x+Flappy::kPipeW+2>=Flappy::kBirdX && g.pipe(1).x<target.x)target=g.pipe(1);
    const float desired=target.gapTop+Flappy::kGap/2-3;
    if(g.birdY()>desired && g.velocity()>=0)g.flap(t);
    g.tick(t);assert(g.state()==Flappy::State::Playing);
    for(int i=0;i<2;++i){assert(g.pipe(i).gapTop>=14 && g.pipe(i).gapTop<=28);}
  }
  assert(g.score()==30 && g.best()==30);
  g.reset(t);assert(g.score()==0 && g.best()==30);
  // Keep flying into the first pipe outside its opening: pipe, not floor collision.
  g.flap(t);
  for(t+=40;g.state()==Flappy::State::Playing && t<300000;t+=40){
    if(g.birdY()>23 && g.velocity()>=0)g.flap(t);
    g.tick(t);
  }
  assert(g.state()==Flappy::State::Over);
  assert(g.birdY()>=Flappy::kTop && g.birdY()+Flappy::kBirdH<Flappy::kGround);
  assert(g.best()==30);
}
static void appIntegration() {
  App app;app.begin(0); app.wake(60);enter(app,100);
  app.touch(1200); assert(app.game().state()==Flappy::State::Ready);
  press(app,1300,1999);assert(app.game().state()==Flappy::State::Ready);
  press(app,3400,2000);assert(app.game().state()==Flappy::State::Playing);
  app.tick(16000,true);assert(app.displayOn() && !app.dimmed());
  app.showSync(Screen::Weather,16010);assert(app.screen()==Screen::Game);
  app.tick(16020,false);
  press(app,16100,1000);assert(app.game().state()==Flappy::State::Ready);
  app.touch(17200);assert(app.game().state()==Flappy::State::Ready);
  press(app,17300);assert(app.screen()==Screen::Snake);
  press(app,17500,3000);assert(app.screen()==Screen::Pet);
  App timer;timer.begin(0);timer.wake(60);press(timer,100);press(timer,300);press(timer,1000,1000);
  assert(timer.running());press(timer,2100);press(timer,2300);press(timer,2500);
  assert(timer.screen()==Screen::Game);press(timer,2700,2000);timer.tick(62000);
  assert(timer.finished() && timer.screen()==Screen::Timer && timer.displayOn());
  timer.touch(62100);assert(!timer.finished());
  App sleep;sleep.begin(0);sleep.wake(60);enter(sleep,100);sleep.tick(31000);
  assert(!sleep.displayOn());press(sleep,31100,2000);
  assert(sleep.game().state()==Flappy::State::Ready);
  press(sleep,33200,2000);assert(sleep.game().state()==Flappy::State::Playing);
  // Crossing the home threshold never starts a game.
  App home;home.begin(0);home.wake(60);enter(home,100);
  press(home,1300,3000);assert(home.screen()==Screen::Pet && home.game().state()==Flappy::State::Ready);
  // Modal overlays block both start and flap.
  App modal;modal.begin(0);modal.wake(60);enter(modal,100);
  modal.tick(1200,true);press(modal,1300,2000);modal.touch(3400);
  assert(modal.game().state()==Flappy::State::Ready);
  // A timer interrupting a start hold keeps its notification.
  App interrupted;interrupted.begin(0);interrupted.wake(60);
  press(interrupted,100);press(interrupted,300);press(interrupted,1000,1000);
  press(interrupted,2100);press(interrupted,2300);press(interrupted,2500);
  interrupted.buttonDown(61000);interrupted.tick(62000);interrupted.buttonRelease(2000,63000);
  assert(interrupted.screen()==Screen::Timer && !interrupted.running());
}
int main(){lifecycle();timing();scoring();appIntegration();puts("PASS: Flappy lifecycle, bounds/pipe collisions, fixed timestep, pause/stall/wrap, 30-point run, best score, navigation, sync, sleep and timer preemption");}
