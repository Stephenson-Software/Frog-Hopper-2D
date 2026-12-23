#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <cmath>
#include <iostream>
#include <string>
#include "header/FrogHopper.h"
#include "header/Frog.h"
#include "header/Vehicle.h"
#include "header/usageReporting.h"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>

// In the browser (built with -sASYNCIFY, see web/build.sh) the game's loops would
// never hand control back to the page, so each frame waits here for the next
// animation frame, which also paces the game like vsync does natively.
EM_ASYNC_JS(void, waitForNextFrame, (), {
	await new Promise(function(resolve) { requestAnimationFrame(resolve); });
});

// High scores and achievements go to arcade-social through arcade-scores.js, which
// web/shell.html loads from the game's own origin (vendored from
// https://github.com/Stephenson-Software/arcade-social, clients/js). The client sends
// nothing unless the page is frog-hopper.play.danielstephenson.dev and the player is
// signed in, and its calls never throw; the try/catch covers a page without it.
EM_JS(void, arcadeSubmitScore, (const char* board, double value), {
	try { if (window.ArcadeScores) window.ArcadeScores.submit(UTF8ToString(board), value); } catch (e) {}
});
// Shows the crossing time and the player's best under the game; web/shell.html keeps the best
// in the browser, signed in or not.
EM_JS(void, showCrossing, (double seconds), {
	try { if (window.crossingDone) window.crossingDone(seconds); } catch (e) {}
});
EM_JS(void, arcadeUnlock, (const char* achievement), {
	try { if (window.ArcadeScores) window.ArcadeScores.unlock(UTF8ToString(achievement)); } catch (e) {}
});
// Tells the page how far a player got; arcade counts it without saying who.
EM_JS(void, arcadeReached, (const char* milestone), {
	try { if (window.ArcadeScores) window.ArcadeScores.reached(UTF8ToString(milestone)); } catch (e) {}
});
#endif

FrogHopper::FrogHopper() {
	if (SDL_Init(SDL_INIT_VIDEO) < 0) {
		std::cerr << "SDL could not initialize: " << SDL_GetError() << std::endl;
		return;
	}

	gWindow = SDL_CreateWindow("Frog Hopper", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, SCREEN_WIDTH, SCREEN_HEIGHT, SDL_WINDOW_SHOWN);
	if (gWindow == NULL) {
		std::cerr << "Window could not be created: " << SDL_GetError() << std::endl;
		return;
	}

	gRenderer = SDL_CreateRenderer(gWindow, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
	if (gRenderer == NULL) {
		std::cerr << "Renderer could not be created: " << SDL_GetError() << std::endl;
		return;
	}

	// resolve the assets against the directory holding the executable, so the game can be
	// launched from any working directory
	char* basePath = SDL_GetBasePath();
	if (basePath != NULL) {
		assetPath = std::string(basePath) + "resources/";
		SDL_free(basePath);
	}

	// initialize objects, each car as (x, y, w, h, xspeed, respawn x)
	frog.init(frogX, frogY, frogW, frogH, frogSpeed);	
	bottomCarRight.init(CAR_RIGHT_RESPAWN_X, 550, CAR_WIDTH, CAR_HEIGHT, BOTTOM_CAR_RIGHT_SPEED, CAR_RIGHT_RESPAWN_X);
	topCarRight.init(500, 200, CAR_WIDTH, CAR_HEIGHT, TOP_CAR_RIGHT_SPEED, CAR_RIGHT_RESPAWN_X);
	bottomCarLeft.init(400, 450, CAR_WIDTH, CAR_HEIGHT, BOTTOM_CAR_LEFT_SPEED, CAR_LEFT_RESPAWN_X);
	topCarLeft.init(200, 100, CAR_WIDTH, CAR_HEIGHT, TOP_CAR_LEFT_SPEED, CAR_LEFT_RESPAWN_X);
	
	//  initialize PNG loading
	int imgFlags = IMG_INIT_PNG;
	if ((IMG_Init(imgFlags) & imgFlags) != imgFlags) {
		std::cerr << "SDL_image could not initialize: " << IMG_GetError() << std::endl;
		return;
	}

	initialized = true;
}

// loads one asset into a texture, keying out cyan where the asset needs transparency
SDL_Texture* FrogHopper::loadTexture(std::string fileName, bool useColorKey) {
	std::string path = assetPath + fileName;

	SDL_Surface* temp_surface = IMG_Load(path.c_str());
	if (temp_surface == NULL) {
		std::cerr << "Could not load " << path << ": " << IMG_GetError() << std::endl;
		return NULL;
	}

	if (useColorKey) {
		SDL_SetColorKey(temp_surface, SDL_TRUE, SDL_MapRGB(temp_surface->format, 0, 0xFF, 0xFF));
	}

	SDL_Texture* texture = SDL_CreateTextureFromSurface(gRenderer, temp_surface);
	if (texture == NULL) {
		std::cerr << "Could not create a texture from " << path << ": " << SDL_GetError() << std::endl;
	}

	SDL_FreeSurface(temp_surface);
	return texture;
}

// returns false if any asset failed to load
bool FrogHopper::loadMedia() {
	background = loadTexture("background.png", false);
	frogTexture = loadTexture("frog.png", true);
	carRightTexture = loadTexture("carRight.png", true);
	carLeftTexture = loadTexture("carLeft.png", true);
	loseTexture = loadTexture("playerLose.png", true);
	winTexture = loadTexture("playerWin.png", true);

	return background != NULL && frogTexture != NULL && carRightTexture != NULL &&
		carLeftTexture != NULL && loseTexture != NULL && winTexture != NULL;
}

void FrogHopper::cleanUp() {
	SDL_DestroyTexture(background);
	SDL_DestroyTexture(frogTexture);
	SDL_DestroyTexture(carRightTexture);
	SDL_DestroyTexture(carLeftTexture);
	SDL_DestroyTexture(loseTexture);
	SDL_DestroyTexture(winTexture);
	SDL_DestroyRenderer(gRenderer);
	SDL_DestroyWindow(gWindow);
	IMG_Quit();
	SDL_Quit();
}

// box collision detector
bool FrogHopper::checkCollision(SDL_Rect a, SDL_Rect b) {
	int leftA = a.x;
	int rightA = a.x + a.w;
	int topA = a.y;
	int bottomA = a.y + a.h;
	int leftB = b.x;
	int rightB = b.x + b.w;
	int topB = b.y;
	int bottomB = b.y + b.h;
	
	// check if boxes are not touching
	if (leftA >= rightB) {
		return false;
	}
	if (rightA <= leftB) {
		return false;
	}
	if (topA >= bottomB) {
		return false;
	}
	if (bottomA <= topB) {
		return false;
	}
	
	// otherwise
	return true;
}

void FrogHopper::renderScene() {	
	SDL_RenderCopy(gRenderer, background, NULL, NULL);
	frog.render(gRenderer, frogTexture);
	bottomCarRight.render(gRenderer, carRightTexture, carLeftTexture, "right");
	topCarRight.render(gRenderer, carRightTexture, carLeftTexture, "right");
	bottomCarLeft.render(gRenderer, carRightTexture, carLeftTexture, "left");
	topCarLeft.render(gRenderer, carRightTexture, carLeftTexture, "left");
}

// true once the frog has risen past the top of the window
bool FrogHopper::checkWin() {
	return frog.ypos < -75;
}

// the crossing time, in seconds of game time (the frames since the frog's first hop of
// this attempt at 60 frames a second), rounded to hundredths
double FrogHopper::crossingSeconds() {
	return std::round(crossingFrames * 100.0 / FRAMES_PER_SECOND) / 100.0;
}

// counts this frame towards the crossing once the frog has started moving. a held key that
// only pushes the frog against an edge (e.g. down at the start) does not start it
void FrogHopper::countCrossingFrame(bool frogMoved) {
	if (frogMoved) {
		crossingStarted = true;
	}
	if (crossingStarted) {
		crossingFrames++;
	}
}

// a new attempt starts after each end screen
void FrogHopper::resetCrossing() {
	crossingStarted = false;
	crossingFrames = 0;
}

// reports a crossing to the "fastest-crossing" leaderboard and unlocks "first-win" on the
// first one and "under-five" for one under five seconds, and shows it with the player's best
// (browser build only)
void FrogHopper::reportCrossing() {
	double seconds = crossingSeconds();
	crossings++;
#ifdef __EMSCRIPTEN__
	arcadeSubmitScore("fastest-crossing", seconds);
	showCrossing(seconds);
	if (crossings == 1) {
		arcadeUnlock("first-win");
	}
	if (seconds < QUICK_CROSSING_SECONDS) {
		arcadeUnlock("under-five");
	}
#endif
}

void FrogHopper::gameScreen() {
	SDL_Event e;
	bool running = true;
	while (running) {
		while (SDL_PollEvent(&e) != 0) {
			if (e.type == SDL_QUIT) {
				running = false;
			}
			frog.handleEvent(e);
		}
		SDL_RenderClear(gRenderer);
		renderScene();
		int lastFrogX = frog.xpos;
		int lastFrogY = frog.ypos;
		frog.move(SCREEN_WIDTH, SCREEN_HEIGHT);
		countCrossingFrame(frog.xpos != lastFrogX || frog.ypos != lastFrogY);
#ifdef __EMSCRIPTEN__
		// once per visit: the frog is past both lower lanes, on the middle strip or higher
		if (!halfwayReached && frog.ypos <= HALFWAY_Y) {
			halfwayReached = true;
			arcadeReached("halfway");
		}
#endif

		// if collided with a car, unless the window was closed this frame
		if (running && (checkCollision(frog.collider, bottomCarLeft.collider) ||
			checkCollision(frog.collider, topCarLeft.collider) ||
			checkCollision(frog.collider, bottomCarRight.collider) ||
			checkCollision(frog.collider, topCarRight.collider))) {
			frog.xvel = 0;
			frog.yvel = 0;
			running = endScreen(loseTexture);
			resetCrossing();
		}

		bottomCarRight.move(SCREEN_WIDTH);
		topCarRight.move(SCREEN_WIDTH);
		bottomCarLeft.move(SCREEN_WIDTH);
		topCarLeft.move(SCREEN_WIDTH);
		
		if (running && checkWin()) {
			frog.xvel = 0;
			frog.yvel = 0;
			reportCrossing();
			running = endScreen(winTexture);
			resetCrossing();
		}
		SDL_RenderPresent(gRenderer);
#ifdef __EMSCRIPTEN__
		waitForNextFrame();
#endif
	}
}

// shows an end screen (win or lose) until a key is released or the window is closed,
// returning false only when the window was closed
bool FrogHopper::endScreen(SDL_Texture* texture) {
	frog.ypos = frogY;
	bool showing = true;
	bool running = true;
	SDL_Event e;
	while (showing) {
		while (SDL_PollEvent(&e)) {
			if (e.type == SDL_QUIT) {
				showing = false;
				running = false;
			}
			if (e.type == SDL_KEYUP && e.key.repeat == 0) {
				showing = false;
			}
		}
		SDL_SetRenderDrawColor(gRenderer, 0xFF, 0xFF, 0xFF, 0xFF);
		SDL_RenderClear(gRenderer);
		SDL_RenderCopy(gRenderer, texture, NULL, NULL);
		SDL_RenderPresent(gRenderer);
#ifdef __EMSCRIPTEN__
		waitForNextFrame();
#endif
	}

	return running;
}

int main(int argc, char* args[]) {
	// One startup event to trace, sent in the background; see
	// header/usageReporting.h and the README's "Usage reporting" section.
	// The browser build does not report: there is no curl or config directory there.
#ifndef __EMSCRIPTEN__
	usage_reporting::UsageReporter usageReporting;
	usageReporting.reportStartup();
#endif

	FrogHopper frogHopper;
	if (!frogHopper.initialized) {
		std::cerr << "Frog Hopper could not start up." << std::endl;
		frogHopper.cleanUp();
		return 1;
	}

	if (!frogHopper.loadMedia()) {
		std::cerr << "Frog Hopper could not load its assets." << std::endl;
		frogHopper.cleanUp();
		return 1;
	}

	frogHopper.gameScreen();
	frogHopper.cleanUp();
	return 0;
}