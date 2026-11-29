// Echelon EX-5 BLE console test for Windows 8.1, using the Win32 Bluetooth LE API.
// The bike must already be paired in Windows. Protocol ported from free_ride/lib/services/echelon_device.dart.
#define _WIN32_WINNT 0x0603  // Windows 8.1: compile errors if we touch anything newer
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <setupapi.h>
#include <bthledef.h>
#include <bluetoothleapis.h>
#include <conio.h>
#include <stdio.h>
#include <assert.h>
#include <atomic>
#include <vector>
#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "bluetoothapis.lib")

// Echelon UUIDs are 0bf669XX-45f2-11e7-9598-0800200c9a66; F0/F1 = services, F2 = write, F3/F4 = notify.
static GUID echelonUuid(BYTE xx) { return { 0x0bf66900u | xx, 0x45f2, 0x11e7, { 0x95, 0x98, 0x08, 0x00, 0x20, 0x0c, 0x9a, 0x66 } }; }

static HANDLE g_svc = INVALID_HANDLE_VALUE;
static BTH_LE_GATT_CHARACTERISTIC g_write, g_notify[2];
static std::atomic<int> g_cadence(0), g_resistance(0);
static std::atomic<unsigned> g_packets(0);
static std::atomic<ULONGLONG> g_lastPacket(0);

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

static void printChars(const char* label, const std::vector<BTH_LE_GATT_CHARACTERISTIC>& chars) {
    printf("%s: %u characteristic(s)\n", label, (unsigned)chars.size());
    for (auto& c : chars) {
        if (c.CharacteristicUuid.IsShortUuid) printf("  %04X                                ", c.CharacteristicUuid.Value.ShortUuid);
        else {
            const GUID& g = c.CharacteristicUuid.Value.LongUuid;
            printf("  %08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x", g.Data1, g.Data2, g.Data3, g.Data4[0], g.Data4[1],
                   g.Data4[2], g.Data4[3], g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
        }
        printf("  %s%s%s%s%s\n", c.IsReadable ? "read " : "", c.IsWritable ? "write " : "",
               c.IsWritableWithoutResponse ? "write-no-resp " : "", c.IsNotifiable ? "notify " : "", c.IsIndicatable ? "indicate " : "");
    }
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
    ULONG n = v->DataSize;
    g_packets++;
    g_lastPacket = GetTickCount64();
    if (n == 13 && d[0] == 0xF0 && d[1] == 0xD1) g_cadence = d[10];
    else if (n == 5 && d[0] == 0xF0 && d[1] == 0xD2) g_resistance = d[3];
    else {
        printf("  raw:");
        for (ULONG i = 0; i < n; i++) printf(" %02X", d[i]);
        printf("\n");
    }
}

static BYTE checksum(const BYTE* p, size_t n) { unsigned s = 0; while (n--) s += *p++; return (BYTE)s; }

// Sends body + checksum byte as a write-with-response (same as the phone app).
static HRESULT send(std::initializer_list<BYTE> body) {
    alignas(ULONG) BYTE buf[sizeof(BTH_LE_GATT_CHARACTERISTIC_VALUE) + 16] = {};
    auto v = (PBTH_LE_GATT_CHARACTERISTIC_VALUE)buf;
    for (BYTE b : body) v->Data[v->DataSize++] = b;
    v->Data[v->DataSize] = checksum(v->Data, v->DataSize);
    v->DataSize++;
    return BluetoothGATTSetCharacteristicValue(g_svc, &g_write, v, 0, BLUETOOTH_GATT_FLAG_NONE);
}

static void startSession() {
    for (auto& c : g_notify)
        if (!subscribe(c)) printf("  warning: subscribe failed\n");
    HRESULT hr = S_OK;
    for (int i = 0; i < 4; i++) { hr |= send({ 0xF0, 0xA1, 0x00 }); Sleep(50); }
    hr |= send({ 0xF0, 0xA3, 0x00 }); Sleep(50);
    hr |= send({ 0xF0, 0xA1, 0x00 }); Sleep(50);
    hr |= send({ 0xF0, 0xB0, 0x01, 0x01 });
    printf(SUCCEEDED(hr) ? "Init sequence sent.\n" : "Init sequence: a write failed (0x%08lX)\n", hr);
}

int main() {
    // Self-check: our checksum must reproduce the app's hard-coded init packets.
    const BYTE a1[] = { 0xF0, 0xA1, 0x00 }, b0[] = { 0xF0, 0xB0, 0x01, 0x01 };
    assert(checksum(a1, 3) == 0x91 && checksum(b0, 4) == 0xA2);

    HANDLE f0 = openService(echelonUuid(0xF0));
    if (f0 != INVALID_HANDLE_VALUE) { printChars("Service 0BF669F0", getChars(f0)); CloseHandle(f0); }

    g_svc = openService(echelonUuid(0xF1));
    if (g_svc == INVALID_HANDLE_VALUE) { printf("Echelon service 0BF669F1 not found. Is the bike paired?\n"); return 1; }
    auto chars = getChars(g_svc);
    printChars("Service 0BF669F1", chars);
    if (!findChar(chars, 0xF2, g_write) || !findChar(chars, 0xF3, g_notify[0]) || !findChar(chars, 0xF4, g_notify[1])) {
        printf("Missing Echelon characteristic F2/F3/F4.\n");
        return 1;
    }

    for (auto& c : g_notify) {
        BLUETOOTH_GATT_VALUE_CHANGED_EVENT_REGISTRATION reg = {};
        reg.NumCharacteristics = 1;
        reg.Characteristics[0] = c;
        BLUETOOTH_GATT_EVENT_HANDLE eh;
        HRESULT hr = BluetoothGATTRegisterEvent(g_svc, CharacteristicValueChangedEvent, &reg, onNotify, nullptr, &eh, BLUETOOTH_GATT_FLAG_NONE);
        if (FAILED(hr)) { printf("RegisterEvent failed 0x%08lX\n", hr); return 1; }
    }

    printf("\nPedal! Keys: + / - change resistance, q quits.\n\n");
    ULONGLONG start = GetTickCount64();
    g_lastPacket = start;
    startSession();

    int pollCounter = 1, target = 0;
    unsigned dropouts = 0;
    bool stale = false;
    for (ULONGLONG nextPoll = start;;) {
        if (_kbhit()) {
            int k = _getch();
            if (k == 'q') break;
            if (k == '+' || k == '-') {
                target = max(1, min(32, (target ? target : g_resistance.load()) + (k == '+' ? 1 : -1)));
                HRESULT hr = send({ 0xF0, 0xB1, 0x01, (BYTE)target });
                printf("Set resistance %d: %s\n", target, SUCCEEDED(hr) ? "ok" : "write failed");
            }
        }
        ULONGLONG now = GetTickCount64();
        if (now >= nextPoll) {
            nextPoll = now + 2000;
            HRESULT hr = send({ 0xF0, 0xA0, 0x01, (BYTE)pollCounter });  // keep-alive
            pollCounter = pollCounter >= 255 ? 1 : pollCounter + 1;

            unsigned quiet = (unsigned)((now - g_lastPacket) / 1000), t = (unsigned)((now - start) / 1000);
            int cad = g_cadence;
            printf("[%02u:%02u] cadence %3d rpm  speed %4.1f km/h  resistance %2d  packets %u  quiet %us  dropouts %u%s\n",
                   t / 60, t % 60, cad, cad * 0.375, g_resistance.load(), g_packets.load(), quiet, dropouts,
                   FAILED(hr) ? "  (poll write failed)" : "");
            if (quiet >= 6 && !stale) { stale = true; dropouts++; }
            if (quiet < 6) stale = false;
            if (stale) { printf("No data for %us, resubscribing...\n", quiet); startSession(); }
        }
        Sleep(50);
    }
    CloseHandle(g_svc);
    return 0;
}
