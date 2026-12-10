#include <cassert>
#include <cstdio>
#include <cstdint>
#include <initializer_list>
#include "snake.h"
#include "app.h"
using namespace keychain;

namespace keychain {
struct SnakeTestAccess {
  static void food(Snake& g, uint8_t x, uint8_t y) { g.food_={x,y}; }
  static void position(Snake& g, Snake::Cell a, Snake::Direction d) { g.cells_[0]=a;g.direction_=d; }
  static void loop(Snake& g, bool neck) {
    g.length_=neck?5:4;
    if(neck){g.cells_[0]={2,2};g.cells_[1]={2,3};g.cells_[2]={3,3};g.cells_[3]={3,2};g.cells_[4]={3,1};}
    else{g.cells_[0]={1,1};g.cells_[1]={1,2};g.cells_[2]={2,2};g.cells_[3]={2,1};}
    g.direction_=Snake::Direction::Right;g.food_={0,0};
  }
  static void nearlyFull(Snake& g) {
    g.length_=Snake::kCapacity-1;g.score_=g.length_-4;g.direction_=Snake::Direction::Left;
    uint16_t i=0;
    for(uint8_t x=1;x<Snake::kColumns;++x)g.cells_[i++]={x,0};
    for(uint8_t y=1;y<Snake::kRows;++y)
      for(uint8_t x=0;x<Snake::kColumns;++x)g.cells_[i++]={uint8_t(y%2?Snake::kColumns-1-x:x),y};
    assert(i==g.length_);g.food_={0,0};
  }
};
}
static bool same(Snake::Cell a, Snake::Cell b){return a.x==b.x&&a.y==b.y;}
static void press(App& a,uint32_t now,uint32_t duration=100){a.buttonDown(now);a.buttonRelease(duration,now+duration);}
static void enter(App& a){a.begin(0); a.wake(60);for(int i=0;i<6;++i)press(a,100+i*200);assert(a.screen()==Screen::Snake);}
static void controls(){
  Snake g;g.reset(0);assert(g.state()==Snake::State::Ready);g.turnLeft(0);
  SnakeTestAccess::food(g,0,0);
  g.tick(180);assert(g.direction()==Snake::Direction::Up&&g.body(0).y==5);
  g.turnRight(181);g.tick(360);assert(g.direction()==Snake::Direction::Right&&g.body(0).x==16);
  g.turnRight(361);g.tick(540);assert(g.direction()==Snake::Direction::Down&&g.body(0).y==6);
  g.turnRight(541);g.tick(720);assert(g.direction()==Snake::Direction::Left&&g.body(0).x==15);
  g.start(1000);SnakeTestAccess::food(g,0,0);g.turnLeft(1001);g.turnLeft(1002);g.turnRight(1003);
  g.tick(1180);assert(g.direction()==Snake::Direction::Up);g.tick(1360);assert(g.direction()==Snake::Direction::Left);
  g.tick(1540);assert(g.direction()==Snake::Direction::Left); // Bounded queue ignored third turn.
}
static void collisionGrowthAndWin(){
  Snake g;g.start(0);auto head=g.body(0);SnakeTestAccess::food(g,head.x+1,head.y);g.tick(180);
  assert(g.score()==1&&g.best()==1&&g.length()==5);
  for(uint16_t i=0;i<g.length();++i)assert(!same(g.food(),g.body(i)));
  g.start(1000);SnakeTestAccess::position(g,{29,6},Snake::Direction::Right);g.tick(1180);
  assert(g.state()==Snake::State::Over&&g.best()==1);auto dead=g.body(0);g.tick(1300);assert(same(dead,g.body(0)));
  g.turnRight(1400);assert(g.state()==Snake::State::Playing&&g.score()==0&&g.best()==1);
  g.start(0);SnakeTestAccess::loop(g,false);g.tick(180);assert(g.state()==Snake::State::Playing&&same(g.body(0),{2,1}));
  g.start(0);SnakeTestAccess::loop(g,true);g.tick(180);assert(g.state()==Snake::State::Over);
  g.start(0);SnakeTestAccess::nearlyFull(g);g.tick(80);
  assert(g.state()==Snake::State::Won&&g.length()==Snake::kCapacity&&g.score()==356&&g.best()==356);
  assert(g.food().x==255);g.turnLeft(200);assert(g.state()==Snake::State::Playing&&g.best()==356);
}
static void timing(){
  Snake a,b;a.start(0);b.start(0);SnakeTestAccess::food(a,0,0);SnakeTestAccess::food(b,0,0);
  for(uint32_t t=10;t<=720;t+=10)a.tick(t);
  for(uint32_t t=180;t<=720;t+=180)b.tick(t);
  assert(same(a.body(0),b.body(0)));
  a.toggle(800);auto head=a.body(0);a.turnLeft(801);a.tick(10000);assert(same(head,a.body(0)));
  a.toggle(10000);a.tick(10180);assert(a.body(0).x==head.x+1);
  head=a.body(0);a.tick(20000,true);a.tick(20180);assert(a.body(0).x==head.x+1);
  head=a.body(0);a.tick(30000);assert(same(head,a.body(0)));a.tick(30180);assert(a.body(0).x==head.x+1);
  Snake wrap;wrap.start(UINT32_MAX-90);SnakeTestAccess::food(wrap,0,0);head=wrap.body(0);wrap.tick(89);assert(wrap.body(0).x==head.x+1);
}
static void foodPlacement(){
  Snake g;
  for(uint32_t seed=0;seed<1000;++seed){g.reset(seed);assert(g.food().x<Snake::kColumns&&g.food().y<Snake::kRows);for(uint16_t i=0;i<g.length();++i)assert(!same(g.food(),g.body(i)));}
}
static void integration(){
  App a;enter(a);assert(a.snake().state()==Snake::State::Ready);
  a.touch(1400); a.previousDown(1500); a.previousRelease(100,1600);
  assert(a.screen()==Screen::Game); press(a,1700); assert(a.snake().state()==Snake::State::Ready);
  press(a,1900,1999);assert(a.snake().state()==Snake::State::Ready);
  press(a,4000,2000);assert(a.snake().state()==Snake::State::Playing);
  a.buttonDown(6010);a.buttonRelease(100,6110);assert(a.screen()==Screen::Snake);
  a.tick(6180);assert(a.snake().direction()==Snake::Direction::Up);
  a.previousDown(6190);a.previousRelease(100,6290);
  a.tick(6360);assert(a.snake().direction()==Snake::Direction::Right);
  a.showSync(Screen::Weather,6370);assert(a.screen()==Screen::Snake);
  a.tick(20000,true);assert(a.displayOn()&&!a.dimmed());
  press(a,20100,3000);assert(a.screen()==Screen::Pet);a.previousDown(23200);
  App sleep;enter(sleep);sleep.tick(32000);assert(!sleep.displayOn());
  press(sleep,32100,2000);assert(sleep.snake().state()==Snake::State::Ready);
  press(sleep,34200,2000);assert(sleep.snake().state()==Snake::State::Playing);
  App modal;enter(modal);modal.tick(1400,true);press(modal,1500,2000);
  modal.touch(3600);modal.previousDown(3700);assert(modal.snake().state()==Snake::State::Ready);
  App timer;timer.begin(0); press(timer,100);press(timer,300);press(timer,1000,1000);
  for(int i=0;i<4;++i)press(timer,2100+i*200);
  assert(timer.screen()==Screen::Snake&&timer.running());timer.buttonDown(61000);timer.tick(62000);
  assert(timer.finished()&&timer.screen()==Screen::Timer);timer.buttonRelease(2000,63000);
  assert(!timer.finished()&&!timer.running()); // Acknowledge only, never start game/timer.
}
static void rightHoldExit(){
  for (int state=0; state<4; ++state) {
    App a; enter(a);
    if (state>=1) press(a,1400,2000); // Playing.
    if (state==2) a.touch(3410); // Paused.
    if (state==3) { // Game over.
      for (uint32_t t=3580; t<=7000; t+=180) a.tick(t);
      assert(a.snake().state()==Snake::State::Over);
    }
    a.previousDown(8000);
    a.previousRelease(1999,9999);
    assert(a.screen()==Screen::Snake);
    a.previousDown(10100);
    a.previousRelease(2000,12100);
    assert(a.screen()==Screen::Pet);
    a.previousDown(12200);
  }
  App sleep; enter(sleep); sleep.tick(32000);
  assert(!sleep.displayOn());
  sleep.previousDown(32100);
  sleep.previousRelease(2000,34100);
  assert(sleep.screen()==Screen::Pet && sleep.displayOn());
  App timer; timer.begin(0);
  press(timer,100); press(timer,300); press(timer,1000,1000);
  for(int i=0;i<4;++i) press(timer,2100+i*200);
  timer.previousDown(61900); timer.tick(62000);
  timer.previousRelease(10000,71900);
  assert(timer.screen()==Screen::Timer && timer.finished());
  // Long holds and millis wraparound still return to the first page.
  App wrap; enter(wrap); wrap.previousDown(UINT32_MAX-500);
  wrap.previousRelease(10000,9499);
  assert(wrap.screen()==Screen::Pet);
}
static void gameStartGate(){
  for (bool snake : {false,true}) {
    for (uint32_t held : {1999u,2000u,2999u,3000u}) {
      App a; a.begin(0);
      for (int i=0;i<(snake?6:5);++i) press(a,100+i*200);
      const Screen page=snake?Screen::Snake:Screen::Game;
      assert(a.screen()==page);
      press(a,2000,held);
      if (held==3000) { assert(a.screen()==Screen::Pet); continue; }
      assert(a.screen()==page);
      const bool playing=snake?a.snake().state()==Snake::State::Playing:
          a.game().state()==Flappy::State::Playing;
      assert(playing==(held>=2000));
    }
    App retry;retry.begin(0);
    for (int i=0;i<(snake?6:5);++i) press(retry,100+i*200);
    press(retry,2000,2000);
    for(uint32_t t=4040;t<=10000;t+=40)retry.tick(t);
    assert(snake?retry.snake().state()==Snake::State::Over:
                 retry.game().state()==Flappy::State::Over);
    retry.touch(10100);
    assert(snake?retry.snake().state()==Snake::State::Over:
                 retry.game().state()==Flappy::State::Over);
    press(retry,11000,1999);
    assert(snake?retry.snake().state()==Snake::State::Over:
                 retry.game().state()==Flappy::State::Over);
    press(retry,14000,2000);
    assert(snake?retry.snake().state()==Snake::State::Playing:
                 retry.game().state()==Flappy::State::Playing);
  }
}
int main(){controls();collisionGrowthAndWin();timing();foodPlacement();integration();rightHoldExit();gameStartGate();puts("PASS: Snake controls, physics, navigation, GPIO7 exit; both games require GPIO3 hold 2s for start/retry");}
