#include <windows.h>
#include <string>
#include <fstream>
#include <cstring>
#include <cstdint>

// ------------------------- Globals -------------------------
HBITMAP hBitmap = NULL;
BYTE* pixelData = nullptr;
int imgWidth = 0, imgHeight = 0, imgStride = 0;

HWND hEdit = nullptr;
HWND hButton = nullptr;
std::wstring loadedFile;

// ------------------------- CRC32 -------------------------
static uint32_t crc32_table[256];
static bool crc32_table_init = false;
static void init_crc32_table() {
    if (crc32_table_init) return;
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t crc = i;
        for (int j = 0; j < 8; ++j) {
            if (crc & 1) crc = (crc >> 1) ^ 0xEDB88320u;
            else crc >>= 1;
        }
        crc32_table[i] = crc;
    }
    crc32_table_init = true;
}
static uint32_t compute_crc32(const unsigned char* data, size_t len) {
    init_crc32_table();
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        uint8_t idx = (uint8_t)((crc ^ data[i]) & 0xFF);
        crc = (crc >> 8) ^ crc32_table[idx];
    }
    return crc ^ 0xFFFFFFFFu;
}

// ------------------------- Header (18 bytes / 6 pixels) -------------------------
struct StegHeader {
    char magic[4];
    uint8_t version;
    uint8_t reserved;
    uint32_t msg_len;
    uint32_t crc32;
    uint8_t extra[4];
};

static void write_header_to_pixels(BYTE* pixelData, const unsigned char* header_bytes, int header_len = 18) {
    for (int i = 0; i < header_len; ++i) {
        int pixel = i / 3;
        int channel = i % 3;
        pixelData[pixel * 4 + channel] = header_bytes[i];
    }
}

static bool read_header_from_pixels(const BYTE* pixelData, StegHeader& out) {
    unsigned char buf[18];
    for (int i = 0; i < 18; ++i) {
        int pixel = i / 3;
        int channel = i % 3;
        buf[i] = pixelData[pixel * 4 + channel];
    }
    memcpy(out.magic, buf + 0, 4);
    out.version = buf[4];
    out.reserved = buf[5];
    out.msg_len = (uint32_t)buf[6] | ((uint32_t)buf[7] << 8) | ((uint32_t)buf[8] << 16) | ((uint32_t)buf[9] << 24);
    out.crc32 = (uint32_t)buf[10] | ((uint32_t)buf[11] << 8) | ((uint32_t)buf[12] << 16) | ((uint32_t)buf[13] << 24);
    memcpy(out.extra, buf + 14, 4);
    if (out.magic[0] != 'S' || out.magic[1] != 'T' || out.magic[2] != 'E' || out.magic[3] != 'G') return false;
    return true;
}

static void insert_header_and_update(BYTE* pixelData, uint32_t msg_len, const unsigned char* message) {
    unsigned char header[18];
    header[0] = 'S'; header[1] = 'T'; header[2] = 'E'; header[3] = 'G';
    header[4] = 0x01;
    header[5] = 0x00;
    header[6] = (uint8_t)(msg_len & 0xFF);
    header[7] = (uint8_t)((msg_len >> 8) & 0xFF);
    header[8] = (uint8_t)((msg_len >> 16) & 0xFF);
    header[9] = (uint8_t)((msg_len >> 24) & 0xFF);
    uint32_t crc = compute_crc32(message, msg_len);
    header[10] = (uint8_t)(crc & 0xFF);
    header[11] = (uint8_t)((crc >> 8) & 0xFF);
    header[12] = (uint8_t)((crc >> 16) & 0xFF);
    header[13] = (uint8_t)((crc >> 24) & 0xFF);
    header[14] = header[15] = header[16] = header[17] = 0x00;

    write_header_to_pixels(pixelData, header, 18);

    HDC hdc = GetDC(NULL);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = imgWidth;
    bi.bmiHeader.biHeight = -imgHeight;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    SetDIBits(hdc, hBitmap, 0, imgHeight, pixelData, &bi, DIB_RGB_COLORS);
    ReleaseDC(NULL, hdc);
}

// ------------------------- LSB Embed/Extract -------------------------
void EmbedLSB(const char* msg)
{
    if (!pixelData) return;
    const int header_pixels = 6;
    const int header_channels = header_pixels * 3;
    uint64_t total_channels = (uint64_t)imgWidth * (uint64_t)imgHeight * 3ULL;
    int len = (int)strlen(msg);
    uint64_t needed_bits = (uint64_t)len * 8ULL + 8ULL;
    if (needed_bits > (total_channels - header_channels)) {
        MessageBoxA(NULL, "Message too large to fit in image (consider using a larger image).", "Error", MB_OK | MB_ICONERROR);
        return;
    }
    insert_header_and_update(pixelData, (uint32_t)len, (const unsigned char*)msg);
    int bitIndex = header_channels;
    for (int i = 0; i < len; i++) {
        for (int b = 0; b < 8; b++) {
            int pixel = bitIndex / 3;
            int channel = bitIndex % 3;
            BYTE bit = (msg[i] >> b) & 1;
            pixelData[pixel * 4 + channel] = (pixelData[pixel * 4 + channel] & 0xFE) | bit;
            bitIndex++;
        }
    }
    for (int b = 0; b < 8; b++) {
        int pixel = bitIndex / 3;
        int channel = bitIndex % 3;
        pixelData[pixel * 4 + channel] &= 0xFE;
        bitIndex++;
    }
    HDC hdc = GetDC(NULL);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = imgWidth;
    bi.bmiHeader.biHeight = -imgHeight;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    SetDIBits(hdc, hBitmap, 0, imgHeight, pixelData, &bi, DIB_RGB_COLORS);
    ReleaseDC(NULL, hdc);
}

std::string ExtractLSB()
{
    std::string result;
    if (!pixelData) return result;

    StegHeader hdr{};
    if (!read_header_from_pixels(pixelData, hdr)) return std::string();

    if (hdr.msg_len > (uint32_t)imgWidth * (uint32_t)imgHeight) return std::string();

    uint32_t len = hdr.msg_len;
    result.resize(len);

    const int header_pixels = 6;
    int bitIndex = header_pixels * 3;

    for (uint32_t i = 0; i < len; ++i) {
        unsigned char c = 0;
        for (int b = 0; b < 8; ++b) {
            int pixel = bitIndex / 3;
            int channel = bitIndex % 3;
            BYTE bit = pixelData[pixel * 4 + channel] & 1;
            c |= (bit << b);
            ++bitIndex;
        }
        result[i] = (char)c;
    }

    uint32_t computed = compute_crc32((const unsigned char*)result.data(), result.size());
    if (computed != hdr.crc32) return std::string();

    return result;
}

// ------------------------- Load/Save -------------------------
void LoadPixels(HDC hdc)
{
    if (!hBitmap) return;
    BITMAP bm;
    GetObject(hBitmap, sizeof(bm), &bm);
    imgWidth = bm.bmWidth;
    imgHeight = bm.bmHeight;

    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = imgWidth;
    bi.bmiHeader.biHeight = -imgHeight;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    imgStride = imgWidth * 4;
    if (!pixelData)
        pixelData = new BYTE[imgStride * imgHeight];

    GetDIBits(hdc, hBitmap, 0, imgHeight, pixelData, &bi, DIB_RGB_COLORS);
}

bool SaveBMP(const std::wstring& path)
{
    if (!pixelData) return false;

    std::ofstream file(path, std::ios::binary);
    if (!file) return false;

    BITMAPFILEHEADER bfh{};
    BITMAPINFOHEADER bih{};

    bih.biSize = sizeof(BITMAPINFOHEADER);
    bih.biWidth = imgWidth;
    bih.biHeight = imgHeight;
    bih.biPlanes = 1;
    bih.biBitCount = 24;
    bih.biCompression = BI_RGB;

    int rowSize = (imgWidth * 3 + 3) & ~3;
    bih.biSizeImage = rowSize * imgHeight;

    bfh.bfType = 0x4D42;
    bfh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    bfh.bfSize = bfh.bfOffBits + bih.biSizeImage;

    file.write(reinterpret_cast<char*>(&bfh), sizeof(bfh));
    file.write(reinterpret_cast<char*>(&bih), sizeof(bih));

    BYTE padding[3] = { 0,0,0 };
    int padSize = rowSize - imgWidth * 3;

    for (int y = imgHeight - 1; y >= 0; y--) {
        for (int x = 0; x < imgWidth; x++) {
            int idx = (y * imgWidth + x) * 4;
            file.put(pixelData[idx + 0]);
            file.put(pixelData[idx + 1]);
            file.put(pixelData[idx + 2]);
        }
        if (padSize > 0)
            file.write(reinterpret_cast<char*>(padding), padSize);
    }

    file.close();
    return true;
}

// ------------------------- File Dialogs -------------------------
std::wstring OpenFileDialog(HWND hwnd)
{
    OPENFILENAME ofn{};
    wchar_t file[260] = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"BMP Files\0*.bmp\0All\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = 260;
    return GetOpenFileName(&ofn) ? file : L"";
}

std::wstring SaveFileDialog(HWND hwnd)
{
    OPENFILENAME ofn{};
    wchar_t file[260] = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"BMP Files\0*.bmp\0All\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = 260;
    return GetSaveFileName(&ofn) ? file : L"";
}

// ------------------------- RendererGDI -------------------------
void RenderBitmap(HWND hwnd, HDC hdc)
{
    if (!hBitmap) return;

    HDC memDC = CreateCompatibleDC(hdc);
    SelectObject(memDC, hBitmap);

    BITMAP bm;
    GetObject(hBitmap, sizeof(bm), &bm);
    BitBlt(hdc, 0, 0, bm.bmWidth, bm.bmHeight, memDC, 0, 0, SRCCOPY);

    DeleteDC(memDC);
}

// ------------------------- CompareBMPStrict -------------------------
struct CompareResult {
    int pixelsModified = 0;
    int channelsModified = 0;
    int bitsLSBModified = 0;
};

CompareResult CompareBMPStrict(BYTE* dataA, BYTE* dataB, int width, int height, int strideA, int strideB)
{
    CompareResult res;

    for (int y = 0; y < height; y++)
    {
        BYTE* rowA = dataA + y * strideA;
        BYTE* rowB = dataB + y * strideB;

        for (int x = 0; x < width; x++)
        {
            bool pixelDiff = false;
            for (int c = 0; c < 3; c++)
            {
                if (rowA[x * 4 + c] != rowB[x * 4 + c])
                {
                    res.channelsModified++;
                    pixelDiff = true;
                }
                if ((rowA[x * 4 + c] & 1) != (rowB[x * 4 + c] & 1))
                    res.bitsLSBModified++;
            }
            if (pixelDiff) res.pixelsModified++;
        }
    }

    return res;
}

// ------------------------- Window Proc -------------------------
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_CREATE:
    {
        HMENU hMenu = CreateMenu();
        HMENU hFile = CreatePopupMenu();
        AppendMenu(hFile, MF_STRING, 1, L"Ouvrir...");
        AppendMenu(hFile, MF_STRING, 2, L"Sauvegarder...");
        AppendMenu(hMenu, MF_POPUP, (UINT_PTR)hFile, L"Fichier");

        HMENU hSteg = CreatePopupMenu();
        AppendMenu(hSteg, MF_STRING, 3, L"Integrer message...");
        AppendMenu(hSteg, MF_STRING, 4, L"Extraire message...");
        AppendMenu(hSteg, MF_STRING, 5, L"Comparer deux images...");
        AppendMenu(hMenu, MF_POPUP, (UINT_PTR)hSteg, L"Outils");

        SetMenu(hwnd, hMenu);
        break;
    }

    case WM_COMMAND:
        switch (LOWORD(wParam))
        {
        case 1: // Ouvrir
        {
            loadedFile = OpenFileDialog(hwnd);
            if (!loadedFile.empty())
            {
                hBitmap = (HBITMAP)LoadImage(NULL, loadedFile.c_str(), IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_CREATEDIBSECTION);
                if (!hBitmap) { MessageBox(hwnd, L"Impossible de charger l'image", L"Erreur", MB_OK); break; }
                HDC hdc = GetDC(hwnd);
                LoadPixels(hdc);
                ReleaseDC(hwnd, hdc);
                InvalidateRect(hwnd, nullptr, TRUE);
            }
            break;
        }
        case 2: // Sauvegarder
        {
            auto file = SaveFileDialog(hwnd);
            if (!file.empty()) {
                if (file.find(L".bmp") == std::wstring::npos && file.find(L".BMP") == std::wstring::npos)
                    file += L".bmp";
                if (!SaveBMP(file))
                    MessageBox(hwnd, L"Erreur lors de la sauvegarde", L"Erreur", MB_OK | MB_ICONERROR);
            }
            break;
        }
        case 3: // Intégrer
            if (!hEdit)
            {
                hEdit = CreateWindowEx(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL, 300, 520, 200, 25, hwnd, NULL, NULL, NULL);
                hButton = CreateWindowEx(0, L"BUTTON", L"Valider", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 510, 520, 80, 25, hwnd, (HMENU)1001, NULL, NULL);
                SetFocus(hEdit);
            }
            break;
        case 4: // Extraire
        {
            std::string msg = ExtractLSB();
            if (msg.empty()) {
                MessageBox(hwnd, L"Aucun message valide trouve ou message corrompu.", L"Extraction", MB_OK | MB_ICONWARNING);
            }
            else {
                MessageBoxA(hwnd, msg.c_str(), "Message extrait", MB_OK);
            }
            break;
        }
        case 5: // Comparer deux images
        {
            std::wstring file2 = OpenFileDialog(hwnd);
            if (file2.empty()) break;

            HBITMAP hBitmap2 = (HBITMAP)LoadImage(NULL, file2.c_str(), IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_CREATEDIBSECTION);
            if (!hBitmap2) { MessageBox(hwnd, L"Impossible de charger la deuxième image", L"Erreur", MB_OK); break; }

            BITMAP bm2;
            GetObject(hBitmap2, sizeof(bm2), &bm2);
            int width2 = bm2.bmWidth;
            int height2 = bm2.bmHeight;
            int stride2 = width2 * 4;
            BYTE* data2 = new BYTE[stride2 * height2];

            HDC hdc = GetDC(hwnd);
            BITMAPINFO bi = {};
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = width2;
            bi.bmiHeader.biHeight = -height2;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            GetDIBits(hdc, hBitmap2, 0, height2, data2, &bi, DIB_RGB_COLORS);
            ReleaseDC(hwnd, hdc);

            if (width2 != imgWidth || height2 != imgHeight)
            {
                MessageBox(hwnd, L"Images de tailles differentes : comparaison impossible", L"Erreur", MB_OK);
                delete[] data2;
                DeleteObject(hBitmap2);
                break;
            }

            CompareResult res = CompareBMPStrict(pixelData, data2, imgWidth, imgHeight, imgStride, stride2);
            delete[] data2;
            DeleteObject(hBitmap2);

            wchar_t msg[256];
            swprintf_s(msg, 256, L"Pixels modifies : %d\nCanaux modifies : %d\nBits LSB modifies : %d\n%s",
                res.pixelsModified,
                res.channelsModified,
                res.bitsLSBModified,
                res.pixelsModified == 0 ? L"Aucune difference detectee." : L"Differences detectees : image modifiee.");

            MessageBox(hwnd, msg, L"Resultat comparaison", MB_OK);
            break;
        }
        case 1001: // Valider message
        {
            wchar_t buffer[512] = {};
            GetWindowText(hEdit, buffer, 512);
            char msg[512] = {};
            size_t converted = 0;
            wcstombs_s(&converted, msg, 512, buffer, _TRUNCATE);
            EmbedLSB(msg);
            DestroyWindow(hEdit);
            DestroyWindow(hButton);
            hEdit = nullptr; hButton = nullptr;
            break;
        }
        }
        break;

    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RenderBitmap(hwnd, hdc);
        EndPaint(hwnd, &ps);
        break;
    }

    case WM_DESTROY:
        if (pixelData) delete[] pixelData;
        PostQuitMessage(0);
        break;

    default:
        return DefWindowProc(hwnd, msg, wParam, lParam);
    }
    return 0;
}

// ------------------------- WinMain -------------------------
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PWSTR lpCmdLine, int nCmdShow)
{
    WNDCLASS wc = {};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = L"StegWindow";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    RegisterClass(&wc);

    HWND hwnd = CreateWindowEx(0, wc.lpszClassName, L"Steganographie LSB", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 800, 600, NULL, NULL, hInstance, NULL);

    ShowWindow(hwnd, nCmdShow);

    MSG msg = {};
    while (GetMessage(&msg, NULL, 0, 0))
    {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    return 0;
}
