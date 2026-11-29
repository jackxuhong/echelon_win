#pragma once

struct BikeData {
    bool connected;
    int cadence;     // rpm, 0 when the bike has gone quiet
    int resistance;  // 1..32 (0 until the bike reports it)
};

void bikeStart(bool sim);  // starts the background connection thread
BikeData bikeRead();
void bikeSetResistance(int level);  // sent from the background thread
void bikeSimTogglePedal();          // --sim only
