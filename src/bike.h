#pragma once

struct BikeData {
    bool connected;
    int cadence;     // rpm, 0 when the bike has gone quiet
    int resistance;  // 1..32 (0 until the bike reports it)
};

void bikeStart(bool sim);  // starts the background threads for the bike and the heart-rate monitor
void bikeConnect(bool on);  // connect to both, or let them go so they can sleep (--sim stays connected)
BikeData bikeRead();
void bikeSetResistance(int level);  // sent from the background thread
void bikeSimTogglePedal();          // --sim only
int heartRate();                    // bpm, 0 when no monitor has sent anything for 5 s

// Heart Rate Measurement (0x2A37): flags byte, then the rate as uint8, or uint16 if flag bit 0 is set. 0 = unusable.
inline int parseHeartRate(const unsigned char* d, unsigned n) {
    if (n < 2) return 0;
    if (!(d[0] & 1)) return d[1];
    return n < 3 ? 0 : d[1] | d[2] << 8;
}
