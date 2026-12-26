#pragma once
// Built-in example parts, numbered from 1. makeDemo returns an empty document for unknown numbers.

#include "Document.h"

constexpr int kDemoCount = 40;

Shape    makeRect(int id, Vector2 pos, float w, float h, float r = 0);
Shape    makeCircle(int id, Vector2 c, float d);
Document makeDemo(int n);
const char* demoName(int n);  // a short title for the Examples menu
// The examples offered in the Examples menu and on the start panel (the others are small test parts
// used by the self-check and for screenshots).
const std::vector<int>& listedDemos();
