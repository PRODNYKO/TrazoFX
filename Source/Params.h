#pragma once
static const double kThrowDiv[] = { 2, 3, 4.0/3, 1, 1.5, 2.0/3, 0.5, 0.75, 1.0/3, 0.25, 0.375, 1.0/6 }; // negras
static const char* const kThrowName[] = { "1/2","1/2.","1/2T","1/4","1/4.","1/4T","1/8","1/8.","1/8T","1/16","1/16.","1/16T" };
static const double kStutDiv[] = { 0, 2, 4.0/3, 1, 0.5, 0.25, 0.125 };
static const char* const kStutName[] = { "DRY","1/2","1/3","1/4","1/8","1/16","1/32" };

struct Knob { const char* name; float lo, hi, step, def; int idx; }; // idx -1 = amount
static const Knob kKnobs[6][16] = {
    { {"MIX",0,1,0.01f,1,-1}, {"DRY",0,1,0.01f,1,0}, {"WET",0,1,0.01f,0.8f,1}, {"REVERB SIZE",0,1,0.01f,0.6f,2}, {"DECAY",0,1,0.01f,0.6f,3}, {"RISE (negras)",0.5f,8,0.5f,2,4}, {"FILTER (Hz)",500,16000,100,7000,5} },
    { {"DIVISION",0,6,1,4,0}, {"RATE (x1 x2 x4)",0,2,1,0,1}, {"GATE",0.1f,1,0.01f,0.8f,2}, {"REPEAT",1,16,1,4,3}, {"DRY",0,1,0.01f,0,4}, {"WET",0,1,0.01f,1,5}, {"DECAY",0,1,0.01f,0.2f,6} },
    { {"DRY",0,1,0.01f,0,0} },
    { {"INTENSIDAD",0,1,0.01f,1,-1} },
    { {"DIVISION",0,11,1,3,0}, {"FEEDBACK",0,0.9f,0.01f,0.4f,1}, {"ANCHO",0,1,0.01f,0.5f,2}, {"DRY",0,1,0.01f,1,3}, {"WET",0,1,0.01f,0.7f,4} },
    { {"PITCH (st)",-24,0,1,-7,0}, {"FINE (cents)",-100,100,1,0,1}, {"FORMANT",-12,12,0.5f,-4,2}, {"PRESERVAR",0,1,1,1,3}, {"DRIVE",0,1,0.01f,0,4}, {"SAT: 0 soft 1 tubo 2 hard",0,2,1,1,5}, {"CALIDEZ",0,1,0.01f,0.2f,6}, {"LOW dB",-12,12,0.5f,2,7},
      {"LOW MID dB",-12,12,0.5f,-2,8}, {"HIGH MID dB",-12,12,0.5f,0,9}, {"HIGH dB",-12,12,0.5f,0,10}, {"PRESENCE dB",-12,12,0.5f,3,11}, {"AIR dB",-12,12,0.5f,1,12}, {"DRY",0,1,0.01f,0,13}, {"WET",0,1,0.01f,1,14}, {"SALIDA dB",-18,12,0.5f,0,15} } };
inline void setDefaults (float* p, int fx) { for (const auto& k : kKnobs[fx]) if (k.name && k.idx >= 0) p[k.idx] = k.def; }
