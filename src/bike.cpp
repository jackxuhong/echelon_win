// Echelon bike over the Win32 Bluetooth LE API (the bike must be paired in Windows).
// Same protocol and reconnect behaviour as echelon_test.cpp, which was proven on the tablet.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <setupapi.h>
#include <bthledef.h>
#include <bluetoothleapis.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <initializer_list>
#include <vector>
#include "bike.h"
#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "bluetoothapis.lib")

// Echelon UUIDs are 0bf669XX-45f2-11e7-9598-0800200c9a66: F1 = service, F2 = write, F3/F4 = notify.
static GUID echelonUuid(BYTE xx) { return { 0x0bf66900u | xx, 0x45f2, 0x11e7, { 0x95, 0x98, 0x08, 0x00, 0x20, 0x0c, 0x9a, 0x66 } }; }

static bool g_sim;
static HANDLE g_svc = INVALID_HANDLE_VALUE;
static BTH_LE_GATT_CHARACTERISTIC g_write, g_notify[2];
static std::atomic<int> g_cadence(0), g_actualRes(0), g_cmdLevel(0);
static std::atomic<unsigned> g_cmdSeq(0);
static std::atomic<ULONGLONG> g_lastPacket(0), g_lastData(0), g_cmdTime(0);
static std::atomic<bool> g_simPedal(true);

static HANDLE openService(const GUID& svc) {
    HANDLE h = INVALID_HANDLE_VALUE;
    HDEVINFO di = SetupDiGetClassDevsW(&svc, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (di == INVALID_HANDLE_VALUE) return h;
    SP_DEVICE_INTERFACE_DATA ifd = { sizeof ifd };
    if (SetupDiEnumDeviceInterfaces(di, nullptr, &svc, 0, &ifd)) {
        DWORD size = 0;
        SetupDiGetDeviceInterfaceDetailW(di, &ifd, nullptr, 0, &size, nullptr);
        std::vector<BYTE> buf(size);
        auto det = (PSP_DEVICE_INTERFACE_DETAIL_DATA_W)buf.data();
        det->cbSize = sizeof *det;
        if (SetupDiGetDeviceInterfaceDetailW(di, &ifd, det, size, nullptr, nullptr))
            h = CreateFileW(det->DevicePath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            nullptr, OPEN_EXISTING, 0, nullptr);
    }
    SetupDiDestroyDeviceInfoList(di);
    return h;
}

static std::vector<BTH_LE_GATT_CHARACTERISTIC> getChars(HANDLE h) {
    USHORT n = 0;
    BluetoothGATTGetServices(h, 0, nullptr, &n, BLUETOOTH_GATT_FLAG_NONE);
    std::vector<BTH_LE_GATT_SERVICE> svcs(n);
    if (!n || FAILED(BluetoothGATTGetServices(h, n, svcs.data(), &n, BLUETOOTH_GATT_FLAG_NONE))) return {};
    BluetoothGATTGetCharacteristics(h, &svcs[0], 0, nullptr, &n, BLUETOOTH_GATT_FLAG_NONE);
    std::vector<BTH_LE_GATT_CHARACTERISTIC> chars(n);
    if (!n || FAILED(BluetoothGATTGetCharacteristics(h, &svcs[0], n, chars.data(), &n, BLUETOOTH_GATT_FLAG_NONE))) return {};
    return chars;
}

static bool findChar(const std::vector<BTH_LE_GATT_CHARACTERISTIC>& chars, BYTE xx, BTH_LE_GATT_CHARACTERISTIC& out) {
    GUID want = echelonUuid(xx);
    for (auto& c : chars)
        if (!c.CharacteristicUuid.IsShortUuid && IsEqualGUID(c.CharacteristicUuid.Value.LongUuid, want)) { out = c; return true; }
    return false;
}

// Writes the CCCD; repeated after a dropout because an unbonded bike forgets subscriptions on reconnect.
static bool subscribe(BTH_LE_GATT_CHARACTERISTIC& c) {
    USHORT n = 0;
    BluetoothGATTGetDescriptors(g_svc, &c, 0, nullptr, &n, BLUETOOTH_GATT_FLAG_NONE);
    std::vector<BTH_LE_GATT_DESCRIPTOR> d(n);
    if (!n || FAILED(BluetoothGATTGetDescriptors(g_svc, &c, n, d.data(), &n, BLUETOOTH_GATT_FLAG_NONE))) return false;
    for (auto& x : d)
        if (x.DescriptorType == ClientCharacteristicConfiguration) {
            BTH_LE_GATT_DESCRIPTOR_VALUE v = {};
            v.DescriptorType = ClientCharacteristicConfiguration;
            v.ClientCharacteristicConfiguration.IsSubscribeToNotification = TRUE;
            return SUCCEEDED(BluetoothGATTSetDescriptorValue(g_svc, &x, &v, BLUETOOTH_GATT_FLAG_NONE));
        }
    return false;
}

static void CALLBACK onNotify(BTH_LE_GATT_EVENT_TYPE, PVOID out, PVOID) {
    auto v = ((PBLUETOOTH_GATT_VALUE_CHANGED_EVENT)out)->CharacteristicValue;
    const UCHAR* d = v->Data;
    ULONGLONG now = GetTickCount64();
    g_lastPacket = now;
    if (v->DataSize == 13 && d[0] == 0xF0 && d[1] == 0xD1) { g_cadence = d[10]; g_lastData = now; }
    else if (v->DataSize == 5 && d[0] == 0xF0 && d[1] == 0xD2) g_actualRes = d[3];
}

// Sends body + checksum byte (sum of the body) as a write-with-response, like the phone app.
static HRESULT send(std::initializer_list<BYTE> body) {
    alignas(ULONG) BYTE buf[sizeof(BTH_LE_GATT_CHARACTERISTIC_VALUE) + 16] = {};
    auto v = (PBTH_LE_GATT_CHARACTERISTIC_VALUE)buf;
    BYTE sum = 0;
    for (BYTE b : body) { v->Data[v->DataSize++] = b; sum += b; }
    v->Data[v->DataSize++] = sum;
    return BluetoothGATTSetCharacteristicValue(g_svc, &g_write, v, 0, BLUETOOTH_GATT_FLAG_NONE);
}

static void startSession() {
    for (auto& c : g_notify) subscribe(c);
    for (int i = 0; i < 4; i++) { send({ 0xF0, 0xA1, 0x00 }); Sleep(50); }
    send({ 0xF0, 0xA3, 0x00 }); Sleep(50);
    send({ 0xF0, 0xA1, 0x00 }); Sleep(50);
    send({ 0xF0, 0xB0, 0x01, 0x01 });
}

static bool connect() {
    g_svc = openService(echelonUuid(0xF1));
    if (g_svc == INVALID_HANDLE_VALUE) return false;
    auto chars = getChars(g_svc);
    bool ok = findChar(chars, 0xF2, g_write) && findChar(chars, 0xF3, g_notify[0]) && findChar(chars, 0xF4, g_notify[1]);
    for (int i = 0; ok && i < 2; i++) {
        BLUETOOTH_GATT_VALUE_CHANGED_EVENT_REGISTRATION reg = {};
        reg.NumCharacteristics = 1;
        reg.Characteristics[0] = g_notify[i];
        BLUETOOTH_GATT_EVENT_HANDLE eh;
        ok = SUCCEEDED(BluetoothGATTRegisterEvent(g_svc, CharacteristicValueChangedEvent, &reg, onNotify, nullptr, &eh, BLUETOOTH_GATT_FLAG_NONE));
    }
    if (!ok) { CloseHandle(g_svc); g_svc = INVALID_HANDLE_VALUE; }
    return ok;
}

static DWORD WINAPI bikeThread(LPVOID) {
    unsigned seq = g_cmdSeq;
    if (g_sim) {
        g_actualRes = 5;
        for (;; Sleep(100)) {
            ULONGLONG now = GetTickCount64();
            if (g_cmdSeq != seq) { seq = g_cmdSeq; g_actualRes = g_cmdLevel.load(); }
            g_cadence = g_simPedal ? 80 + (int)(6 * std::sin(now / 4000.0)) : 0;
            g_lastPacket = g_lastData = now;
        }
    }
    while (!connect()) Sleep(3000);
    startSession();
    g_lastPacket = GetTickCount64();
    int poll = 1;
    for (ULONGLONG next = 0;; Sleep(50)) {
        if (g_cmdSeq != seq) { seq = g_cmdSeq; send({ 0xF0, 0xB1, 0x01, (BYTE)g_cmdLevel.load() }); }
        ULONGLONG now = GetTickCount64();
        if (now < next) continue;
        next = now + 2000;
        send({ 0xF0, 0xA0, 0x01, (BYTE)poll });  // keep-alive
        poll = poll >= 255 ? 1 : poll + 1;
        if (now > g_lastPacket + 6000) startSession();  // quiet for 6 s: resubscribe, as in the tested console
    }
}

void bikeStart(bool sim) {
    g_sim = sim;
    CloseHandle(CreateThread(nullptr, 0, bikeThread, nullptr, 0, nullptr));
}

BikeData bikeRead() {
    ULONGLONG now = GetTickCount64(), packet = g_lastPacket, data = g_lastData;
    BikeData d;
    d.connected = packet && now < packet + 6000;
    d.cadence = data && now < data + 3000 ? g_cadence.load() : 0;
    // Show the level just asked for until the bike has had time to confirm it, so quick taps add up.
    d.resistance = now < g_cmdTime + 2000 ? g_cmdLevel.load() : g_actualRes.load();
    return d;
}

void bikeSetResistance(int level) {
    g_cmdLevel = std::clamp(level, 1, 32);
    g_cmdTime = GetTickCount64();
    g_cmdSeq++;
}

void bikeSimTogglePedal() { g_simPedal = !g_simPedal; }
