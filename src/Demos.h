#pragma once
// Built-in example parts, numbered from 1. makeDemo returns an empty document for unknown numbers.

#include "Document.h"

constexpr int kDemoCount = 22;

Shape    makeRect(int id, Vector2 pos, float w, float h, float r = 0);
Shape    makeCircle(int id, Vector2 c, float d);
Document makeDemo(int n);
const char* demoName(int n);  // a short title for the Examples menu
