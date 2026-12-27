#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <commctrl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "resource.h"

#ifdef _MSC_VER
#pragma comment(lib, "comctl32.lib")
#endif

// Версия приложения — единственное место, где она задаётся
#define APP_VERSION L"2.6"

// ID элементов управления
#define ID_COMBO_PORT     101
#define ID_BTN_REFRESH    102
#define ID_BTN_CONNECT    103
#define ID_BTN_LOGIN      104

#define ID_BTN_PUMP_ON    201
#define ID_BTN_PUMP_OFF   202
#define ID_BTN_LIGHT_ON   203
#define ID_BTN_LIGHT_OFF  204
#define ID_BTN_RELAY_TEST 205
#define ID_BTN_PARAMS     206
#define ID_BTN_SAVE       207
#define ID_BTN_CONFIG     208
#define ID_BTN_REBOOT     209
#define ID_BTN_RESET      210

#define ID_EDIT_CUSTOM    301
#define ID_BTN_SEND       302
#define ID_BTN_CLEAR_LOG  303
#define ID_EDIT_LOG       304
#define ID_BTN_SAVE_LOG   305

#define TIMER_READ_SERIAL 1

#define PANEL_WIDTH       480
#define RIGHT_PANEL_W     210
#define WINDOW_W          (PANEL_WIDTH + RIGHT_PANEL_W)
#define WINDOW_H          700

HANDLE hSerial = INVALID_HANDLE_VALUE;
HWND hComboPort, hBtnConnect, hBtnRefresh, hBtnLogin;
HWND hEditCustom, hEditLog, hBtnSaveLog;
HWND g_hWndMain  = NULL;   // главное окно (для тултипов и точечной перерисовки)
HWND g_hTooltip  = NULL;
BOOL g_loggedIn  = FALSE;

BOOL g_connected = FALSE;
wchar_t g_portName[16] = L"—";
unsigned long long g_rxBytes = 0;
unsigned long long g_txBytes = 0;

HBITMAP g_logoBmp = NULL;
int g_logoW = 0, g_logoH = 0;

// -------- Лог --------
void AppendLogUtf8(const char* utf8Text) {
    if (!utf8Text || !utf8Text[0]) return;

    int wLen = MultiByteToWideChar(CP_UTF8, 0, utf8Text, -1, NULL, 0);
    if (wLen <= 0) return;

    wchar_t* wBuf = (wchar_t*)malloc(wLen * sizeof(wchar_t));
    if (!wBuf) return;
    MultiByteToWideChar(CP_UTF8, 0, utf8Text, -1, wBuf, wLen);

    size_t maxOut = (size_t)wLen * 2 + 1;
    wchar_t* wNorm = (wchar_t*)malloc(maxOut * sizeof(wchar_t));
    if (wNorm) {
        size_t j = 0;
        for (int i = 0; wBuf[i] != L'\0'; i++) {
            if (wBuf[i] == L'\n' && (i == 0 || wBuf[i - 1] != L'\r'))
                wNorm[j++] = L'\r';
            wNorm[j++] = wBuf[i];
        }
        wNorm[j] = L'\0';

        int len = GetWindowTextLengthW(hEditLog);
        if (len > 25000) {
            SendMessageW(hEditLog, EM_SETSEL, 0, 10000);
            SendMessageW(hEditLog, EM_REPLACESEL, FALSE, (LPARAM)L"");
            len = GetWindowTextLengthW(hEditLog);
        }
        SendMessageW(hEditLog, EM_SETSEL, (WPARAM)len, (LPARAM)len);
        SendMessageW(hEditLog, EM_REPLACESEL, FALSE, (LPARAM)wNorm);
        // Автоскролл журнала вниз
        SendMessageW(hEditLog, WM_VSCROLL, SB_BOTTOM, 0);
        free(wNorm);
    }
    free(wBuf);
}

void UpdateRightPanel(HWND hwnd) {
    // Перерисовываем только фиолетовую панель, а не всё окно —
    // иначе контролы слева "мерцают" на каждом обновлении счётчиков
    if (!hwnd) return;
    RECT rc;
    GetClientRect(hwnd, &rc);
    RECT rPanel = { PANEL_WIDTH, 0, rc.right, rc.bottom };
    InvalidateRect(hwnd, &rPanel, FALSE);
}

// -------- Состояние подключения / управление кнопками --------
// Кнопки управления активны только после подключения к порту
void SetControlsEnabled(BOOL enable) {
    const int ids[] = {
        ID_BTN_LOGIN,
        ID_BTN_PUMP_ON,  ID_BTN_PUMP_OFF,
        ID_BTN_LIGHT_ON, ID_BTN_LIGHT_OFF, ID_BTN_RELAY_TEST,
        ID_BTN_PARAMS,   ID_BTN_SAVE, ID_BTN_CONFIG,
        ID_BTN_REBOOT,   ID_BTN_RESET, ID_BTN_SEND
    };
    for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
        HWND h = GetDlgItem(g_hWndMain, ids[i]);
        if (h) EnableWindow(h, enable);
    }
}

// -------- Тултипы (подсказки наведения) --------
void AddTip(int id, const wchar_t* text) {
    if (!g_hTooltip) return;
    TOOLINFOW ti = {0};
    ti.cbSize     = sizeof(ti);
    ti.uFlags     = TTF_SUBCLASS | TTF_IDISHWND;
    ti.hwnd       = g_hWndMain;
    ti.uId        = (UINT_PTR)GetDlgItem(g_hWndMain, id);
    ti.lpszText   = (LPWSTR)text;
    SendMessageW(g_hTooltip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
}

void CreateTooltips() {
    g_hTooltip = CreateWindowExW(WS_EX_TOOLWINDOW, TOOLTIPS_CLASSW, NULL,
        WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
        g_hWndMain, NULL, NULL, NULL);
    if (!g_hTooltip) return;
    SetWindowPos(g_hTooltip, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SendMessageW(g_hTooltip, TTM_SETDELAYTIME, TTDT_INITIAL, 300);
    SendMessageW(g_hTooltip, TTM_SETDELAYTIME, TTDT_AUTOPOP, 8000);

    AddTip(ID_BTN_REFRESH,    L"Обновить список COM-портов");
    AddTip(ID_BTN_CONNECT,    L"Открыть или закрыть выбранный последовательный порт (115200, 8N1)");
    AddTip(ID_BTN_LOGIN,      L"Отправить команду авторизации администратора");
    AddTip(ID_BTN_SEND,       L"Отправить введённую команду как есть (или нажмите Enter в поле)");
    AddTip(ID_BTN_CLEAR_LOG,  L"Очистить окно журнала");
    AddTip(ID_BTN_SAVE_LOG,   L"Сохранить журнал в текстовый файл (UTF-8)");
    AddTip(ID_BTN_PUMP_ON,    L"Включить насос (команда /pump_on)");
    AddTip(ID_BTN_PUMP_OFF,   L"Выключить насос (команда /pump_off)");
    AddTip(ID_BTN_LIGHT_ON,   L"Включить подсветку (команда /light_on)");
    AddTip(ID_BTN_LIGHT_OFF,  L"Выключить подсветку (команда /light_off)");
    AddTip(ID_BTN_RELAY_TEST, L"Циклический тест реле в течение 10 секунд");
    AddTip(ID_BTN_PARAMS,     L"Запросить текущий статус и параметры устройства");
    AddTip(ID_BTN_SAVE,       L"Сохранить параметры в энергонезависимую память");
    AddTip(ID_BTN_CONFIG,     L"Перевести устройство в режим точки доступа Wi-Fi для настройки");
    AddTip(ID_BTN_REBOOT,     L"Перезагрузить устройство");
    AddTip(ID_BTN_RESET,      L"Сброс настроек Wi-Fi, VK и расписаний до заводских (с подтверждением)");
}

// Сохранение журнала в файл
void SaveLogFile(HWND hwnd) {
    int len = GetWindowTextLengthW(hEditLog);
    if (len == 0) {
        MessageBoxW(hwnd, L"Журнал пуст — сохранять нечего.", L"Сохранение журнала", MB_OK | MB_ICONINFORMATION);
        return;
    }
    wchar_t* buf = (wchar_t*)malloc(((size_t)len + 1) * sizeof(wchar_t));
    if (!buf) return;
    GetWindowTextW(hEditLog, buf, len + 1);

    OPENFILENAMEW ofn = {0};
    wchar_t file[MAX_PATH] = L"artwat_log.txt";
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = hwnd;
    ofn.lpstrFilter = L"Текстовые файлы (*.txt)\0*.txt\0Все файлы (*.*)\0*.*\0";
    ofn.lpstrFile   = file;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrDefExt = L"txt";
    ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (GetSaveFileNameW(&ofn)) {
        HANDLE hFile = CreateFileW(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile != INVALID_HANDLE_VALUE) {
            int uLen = WideCharToMultiByte(CP_UTF8, 0, buf, -1, NULL, 0, NULL, NULL);
            char* utf8 = (char*)malloc((size_t)uLen);
            DWORD bw = 0;
            if (utf8) {
                WriteFile(hFile, "\xEF\xBB\xBF", 3, &bw, NULL); // UTF-8 BOM, чтобы Notepad корректно открыл кириллицу
                WideCharToMultiByte(CP_UTF8, 0, buf, -1, utf8, uLen, NULL, NULL);
                WriteFile(hFile, utf8, (DWORD)(uLen - 1), &bw, NULL);
                free(utf8);
            }
            CloseHandle(hFile);
        } else {
            MessageBoxW(hwnd, L"Не удалось записать файл.", L"Ошибка", MB_OK | MB_ICONERROR);
        }
    }
    free(buf);
}

// Подкласс поля ручного ввода: Enter отправляет команду
WNDPROC g_oldEditProc = NULL;
LRESULT CALLBACK EditSubProc(HWND hwndE, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CHAR && wp == VK_RETURN) {
        HWND hMain = GetParent(hwndE);
        if (hMain) SendMessageW(hMain, WM_COMMAND, MAKEWPARAM(ID_BTN_SEND, 0), 0);
        return 0;
    }
    return CallWindowProcW(g_oldEditProc, hwndE, msg, wp, lp);
}

// -------- Отправка --------
void SendCommand(const char* cmd) {
    if (hSerial == INVALID_HANDLE_VALUE) {
        AppendLogUtf8("[Локально] Ошибка: сначала подключитесь к COM-порту!\n");
        return;
    }

    char outBuf[512];
    snprintf(outBuf, sizeof(outBuf), "%s\n", cmd);

    DWORD written = 0;
    if (WriteFile(hSerial, outBuf, (DWORD)strlen(outBuf), &written, NULL)) {
        g_txBytes += written;
        char echo[540];
        if (strcmp(cmd, "3468#2550") == 0)
            snprintf(echo, sizeof(echo), ">> [Авторизация администратора...]\n");
        else
            snprintf(echo, sizeof(echo), ">> %s\n", cmd);
        AppendLogUtf8(echo);
    } else {
        AppendLogUtf8("[Локально] Ошибка записи в порт.\n");
    }
}

// -------- COM-порты --------
void RefreshComPorts() {
    SendMessageW(hComboPort, CB_RESETCONTENT, 0, 0);
    wchar_t portName[16];
    wchar_t targetPath[256];
    int found = 0;

    for (int i = 1; i <= 64; i++) {
        swprintf(portName, 16, L"COM%d", i);
        if (QueryDosDeviceW(portName, targetPath, 256) != 0) {
            SendMessageW(hComboPort, CB_ADDSTRING, 0, (LPARAM)portName);
            found++;
        }
    }
    if (found > 0) SendMessageW(hComboPort, CB_SETCURSEL, 0, 0);
}

void DisconnectPort(HWND hwnd) {
    if (hSerial != INVALID_HANDLE_VALUE) {
        CloseHandle(hSerial);
        hSerial = INVALID_HANDLE_VALUE;
    }
    g_connected = FALSE;
    SetWindowTextW(hBtnConnect, L"Подключиться");
    EnableWindow(hComboPort, TRUE);
    EnableWindow(hBtnRefresh, TRUE);
    g_loggedIn = FALSE;
    SetControlsEnabled(FALSE);   // управление доступно только с подключённым портом
    AppendLogUtf8("[Локально] Порт закрыт.\n");
    UpdateRightPanel(hwnd);
}

void ConnectPort(HWND hwnd) {
    wchar_t portName[16] = {0};
    GetWindowTextW(hComboPort, portName, 16);
    if (wcslen(portName) == 0) {
        AppendLogUtf8("[Локально] Выберите COM-порт!\n");
        return;
    }

    wchar_t fullPort[32];
    swprintf(fullPort, 32, L"\\\\.\\%s", portName);

    hSerial = CreateFileW(fullPort, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hSerial == INVALID_HANDLE_VALUE) {
        AppendLogUtf8("[Локально] Не удалось открыть порт (возможно, занят Arduino IDE).\n");
        return;
    }

    DCB dcb = {0};
    dcb.DCBlength = sizeof(dcb);
    GetCommState(hSerial, &dcb);
    dcb.BaudRate = CBR_115200;
    dcb.ByteSize = 8;
    dcb.StopBits = ONESTOPBIT;
    dcb.Parity   = NOPARITY;
    dcb.fDtrControl = DTR_CONTROL_DISABLE;
    dcb.fRtsControl = RTS_CONTROL_DISABLE;
    SetCommState(hSerial, &dcb);

    COMMTIMEOUTS timeouts = {0};
    timeouts.ReadIntervalTimeout = MAXDWORD;
    timeouts.ReadTotalTimeoutMultiplier = 0;
    timeouts.ReadTotalTimeoutConstant = 0;
    timeouts.WriteTotalTimeoutConstant = 500;
    SetCommTimeouts(hSerial, &timeouts);

    PurgeComm(hSerial, PURGE_RXCLEAR | PURGE_TXCLEAR);

    g_connected = TRUE;
    wcsncpy(g_portName, portName, 15);
    g_portName[15] = L'\0';
    g_rxBytes = 0;
    g_txBytes = 0;

    SetWindowTextW(hBtnConnect, L"Отключиться");
    EnableWindow(hComboPort, FALSE);
    EnableWindow(hBtnRefresh, FALSE);
    g_loggedIn = TRUE;               // при подключении сразу уходит авторизация
    SetControlsEnabled(TRUE);        // разблокируем кнопки управления

    char msg[64];
    char portAnsi[16];
    WideCharToMultiByte(CP_UTF8, 0, portName, -1, portAnsi, sizeof(portAnsi), NULL, NULL);
    snprintf(msg, sizeof(msg), "[Локально] Подключено к %s (115200 бод)\n", portAnsi);
    AppendLogUtf8(msg);

    UpdateRightPanel(hwnd);
    SendCommand("3468#2550");
}

BOOL CALLBACK SetChildFont(HWND hwndChild, LPARAM lParam) {
    SendMessageW(hwndChild, WM_SETFONT, (WPARAM)lParam, TRUE);
    return TRUE;
}

// -------- Загрузка BMP-логотипа --------
void LoadLogo() {
    wchar_t exePath[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, exePath, MAX_PATH);
    wchar_t* slash = wcsrchr(exePath, L'\\');
    if (slash) *(slash + 1) = L'\0';

    wchar_t bmpPath[MAX_PATH];
    swprintf(bmpPath, MAX_PATH, L"%sArtWat_logo.bmp", exePath);

    HBITMAP hbmp = (HBITMAP)LoadImageW(NULL, bmpPath, IMAGE_BITMAP, 0, 0,
                                       LR_LOADFROMFILE | LR_CREATEDIBSECTION);
    if (hbmp) {
        BITMAP bm;
        GetObjectW(hbmp, sizeof(bm), &bm);
        g_logoBmp = hbmp;
        g_logoW = bm.bmWidth;
        g_logoH = bm.bmHeight;
    }
}

// -------- Отрисовка правой панели --------
void PaintRightPanel(HDC hdc, RECT* panelRect) {
    HBRUSH hPurple = CreateSolidBrush(RGB(141, 54, 159));
    FillRect(hdc, panelRect, hPurple);
    DeleteObject(hPurple);

    int pw = panelRect->right - panelRect->left;
    int left = panelRect->left;
    int top = panelRect->top;

    RECT stripe = { left, top, left + 4, panelRect->bottom };
    HBRUSH hStripe = CreateSolidBrush(RGB(110, 20, 120));
    FillRect(hdc, &stripe, hStripe);
    DeleteObject(hStripe);

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(255, 255, 255));

    int y = top + 20;
    if (g_logoBmp && g_logoW > 0 && g_logoH > 0) {
        int maxW = pw - 40;
        int drawW = g_logoW, drawH = g_logoH;
        if (drawW > maxW) {
            drawH = drawH * maxW / drawW;
            drawW = maxW;
        }
        HDC memDC = CreateCompatibleDC(hdc);
        HBITMAP old = (HBITMAP)SelectObject(memDC, g_logoBmp);
        int x = left + (pw - drawW) / 2;

        SetStretchBltMode(hdc, HALFTONE);
        SetBrushOrgEx(hdc, 0, 0, NULL);
        StretchBlt(hdc, x, y, drawW, drawH, memDC, 0, 0, g_logoW, g_logoH, SRCCOPY);

        SelectObject(memDC, old);
        DeleteDC(memDC);
        y += drawH + 16;
    } else {
        HFONT hBig = CreateFontW(30, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        HFONT hOld = (HFONT)SelectObject(hdc, hBig);
        RECT rLogo = { left, y, panelRect->right, y + 40 };
        DrawTextW(hdc, L"ARTWAT", -1, &rLogo, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(hdc, hOld);
        DeleteObject(hBig);
        y += 48;
    }

    HFONT hSmall = CreateFontW(14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HFONT hBold  = CreateFontW(15, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HFONT hOldFont = (HFONT)SelectObject(hdc, hSmall);

    RECT rSub = { left, y, panelRect->right, y + 22 };
    DrawTextW(hdc, L"калибровка АСАП ArtWat", -1, &rSub, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    y += 30;

    HPEN hPen = CreatePen(PS_SOLID, 1, RGB(200, 160, 220));
    HPEN hOldPen = (HPEN)SelectObject(hdc, hPen);
    MoveToEx(hdc, left + 20, y, NULL);
    LineTo(hdc, panelRect->right - 20, y);
    SelectObject(hdc, hOldPen);
    DeleteObject(hPen);
    y += 14;

    SelectObject(hdc, hBold);
    RECT rStTitle = { left + 16, y, panelRect->right - 16, y + 20 };
    DrawTextW(hdc, L"СТАТУС", -1, &rStTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    y += 24;

    SelectObject(hdc, hSmall);
    int cx = left + 22, cy = y + 10;
    HBRUSH hInd = CreateSolidBrush(g_connected ? RGB(80, 220, 120) : RGB(220, 80, 80));
    HBRUSH hOldBr = (HBRUSH)SelectObject(hdc, hInd);
    Ellipse(hdc, cx - 6, cy - 6, cx + 6, cy + 6);
    SelectObject(hdc, hOldBr);
    DeleteObject(hInd);

    RECT rState = { cx + 12, y, panelRect->right - 16, y + 20 };
    DrawTextW(hdc, g_connected ? L"Подключено" : L"Отключено", -1, &rState, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    y += 26;

    wchar_t buf[128];
    RECT rPort = { left + 16, y, panelRect->right - 16, y + 20 };
    swprintf(buf, 128, L"Порт: %s", g_connected ? g_portName : L"—");
    DrawTextW(hdc, buf, -1, &rPort, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    y += 22;

    RECT rBaud = { left + 16, y, panelRect->right - 16, y + 20 };
    DrawTextW(hdc, L"Скорость: 115200 бод", -1, &rBaud, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    y += 30;

    hPen = CreatePen(PS_SOLID, 1, RGB(200, 160, 220));
    hOldPen = (HPEN)SelectObject(hdc, hPen);
    MoveToEx(hdc, left + 20, y, NULL);
    LineTo(hdc, panelRect->right - 20, y);
    SelectObject(hdc, hOldPen);
    DeleteObject(hPen);
    y += 14;

    SelectObject(hdc, hBold);
    RECT rStatTitle = { left + 16, y, panelRect->right - 16, y + 20 };
    DrawTextW(hdc, L"ОБМЕН ДАННЫМИ", -1, &rStatTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    y += 24;

    SelectObject(hdc, hSmall);
    RECT rRx = { left + 16, y, panelRect->right - 16, y + 20 };
    swprintf(buf, 128, L"Принято: %llu байт", g_rxBytes);
    DrawTextW(hdc, buf, -1, &rRx, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    y += 22;

    RECT rTx = { left + 16, y, panelRect->right - 16, y + 20 };
    swprintf(buf, 128, L"Отправлено: %llu байт", g_txBytes);
    DrawTextW(hdc, buf, -1, &rTx, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    RECT rVer = { left, panelRect->bottom - 24, panelRect->right, panelRect->bottom - 6 };
    DrawTextW(hdc, L"ArtWat Control Utility v" APP_VERSION, -1, &rVer, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    SelectObject(hdc, hOldFont);
    DeleteObject(hSmall);
    DeleteObject(hBold);
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    switch (uMsg) {
        case WM_CREATE: {
            g_hWndMain = hwnd;
            INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_BAR_CLASSES };
            InitCommonControlsEx(&icc);
            int x0 = 12;

            CreateWindowW(L"BUTTON", L"Подключение", WS_VISIBLE | WS_CHILD | BS_GROUPBOX,
                x0, 8, PANEL_WIDTH - 24, 74, hwnd, NULL, NULL, NULL);

            CreateWindowW(L"STATIC", L"Порт:", WS_VISIBLE | WS_CHILD, x0 + 10, 30, 40, 20, hwnd, NULL, NULL, NULL);
            hComboPort = CreateWindowW(L"COMBOBOX", NULL, WS_VISIBLE | WS_CHILD | CBS_DROPDOWNLIST,
                x0 + 52, 26, 85, 160, hwnd, (HMENU)ID_COMBO_PORT, NULL, NULL);
            hBtnRefresh = CreateWindowW(L"BUTTON", L"O", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
                x0 + 141, 26, 28, 24, hwnd, (HMENU)ID_BTN_REFRESH, NULL, NULL);
            hBtnConnect = CreateWindowW(L"BUTTON", L"Подключиться", WS_VISIBLE | WS_CHILD | BS_DEFPUSHBUTTON,
                x0 + 173, 26, 125, 24, hwnd, (HMENU)ID_BTN_CONNECT, NULL, NULL);
            hBtnLogin = CreateWindowW(L"BUTTON", L"Авторизоваться", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
                x0 + 302, 26, 125, 24, hwnd, (HMENU)ID_BTN_LOGIN, NULL, NULL);

            CreateWindowW(L"BUTTON", L"Ручной ввод команды", WS_VISIBLE | WS_CHILD | BS_GROUPBOX,
                x0, 86, PANEL_WIDTH - 24, 76, hwnd, NULL, NULL, NULL);

            CreateWindowW(L"STATIC", L"Команда:", WS_VISIBLE | WS_CHILD, x0 + 10, 108, 60, 20, hwnd, NULL, NULL, NULL);
            hEditCustom = CreateWindowW(L"EDIT", L"", WS_VISIBLE | WS_CHILD | WS_BORDER | ES_AUTOHSCROLL,
                x0 + 72, 104, 220, 24, hwnd, (HMENU)ID_EDIT_CUSTOM, NULL, NULL);
            CreateWindowW(L"BUTTON", L"Отправить", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
                x0 + 296, 104, 78, 24, hwnd, (HMENU)ID_BTN_SEND, NULL, NULL);
            CreateWindowW(L"BUTTON", L"Очистить", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
                x0 + 378, 104, 72, 24, hwnd, (HMENU)ID_BTN_CLEAR_LOG, NULL, NULL);
            hBtnSaveLog = CreateWindowW(L"BUTTON", L"Сохранить журнал", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
                x0 + 296, 132, 154, 22, hwnd, (HMENU)ID_BTN_SAVE_LOG, NULL, NULL);

            hEditLog = CreateWindowW(
                L"EDIT", L"",
                WS_VISIBLE | WS_CHILD | WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
                x0, 166, PANEL_WIDTH - 24, 222,
                hwnd, (HMENU)ID_EDIT_LOG, NULL, NULL
            );

            CreateWindowW(L"BUTTON", L"Управление реле", WS_VISIBLE | WS_CHILD | BS_GROUPBOX,
                x0, 396, PANEL_WIDTH - 24, 100, hwnd, NULL, NULL, NULL);

            CreateWindowW(L"BUTTON", L"Насос ВКЛ", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
                x0 + 10, 418, 140, 28, hwnd, (HMENU)ID_BTN_PUMP_ON, NULL, NULL);
            CreateWindowW(L"BUTTON", L"Насос ВЫКЛ", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
                x0 + 156, 418, 140, 28, hwnd, (HMENU)ID_BTN_PUMP_OFF, NULL, NULL);
            CreateWindowW(L"BUTTON", L"Тест реле (10с)", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
                x0 + 302, 418, 140, 28, hwnd, (HMENU)ID_BTN_RELAY_TEST, NULL, NULL);

            CreateWindowW(L"BUTTON", L"Свет ВКЛ", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
                x0 + 10, 456, 140, 28, hwnd, (HMENU)ID_BTN_LIGHT_ON, NULL, NULL);
            CreateWindowW(L"BUTTON", L"Свет ВЫКЛ", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
                x0 + 156, 456, 140, 28, hwnd, (HMENU)ID_BTN_LIGHT_OFF, NULL, NULL);
            CreateWindowW(L"BUTTON", L"Статус / Параметры", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
                x0 + 302, 456, 140, 28, hwnd, (HMENU)ID_BTN_PARAMS, NULL, NULL);

            CreateWindowW(L"BUTTON", L"Система и память", WS_VISIBLE | WS_CHILD | BS_GROUPBOX,
                x0, 502, PANEL_WIDTH - 24, 70, hwnd, NULL, NULL, NULL);

            CreateWindowW(L"BUTTON", L"Сохранить", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
                x0 + 10, 524, 100, 28, hwnd, (HMENU)ID_BTN_SAVE, NULL, NULL);
            CreateWindowW(L"BUTTON", L"Режим AP", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
                x0 + 114, 524, 100, 28, hwnd, (HMENU)ID_BTN_CONFIG, NULL, NULL);
            CreateWindowW(L"BUTTON", L"Перезагрузка", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
                x0 + 218, 524, 105, 28, hwnd, (HMENU)ID_BTN_REBOOT, NULL, NULL);
            CreateWindowW(L"BUTTON", L"Сброс настроек", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
                x0 + 327, 524, 115, 28, hwnd, (HMENU)ID_BTN_RESET, NULL, NULL);

            HFONT hFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
            EnumChildWindows(hwnd, SetChildFont, (LPARAM)hFont);

            CreateTooltips();
            SetControlsEnabled(FALSE);   // кнопки активны только после подключения
            // Enter в поле команды = нажатие "Отправить"
            g_oldEditProc = (WNDPROC)SetWindowLongPtrW(hEditCustom, GWLP_WNDPROC, (LONG_PTR)EditSubProc);

            LoadLogo();
            RefreshComPorts();
            SetTimer(hwnd, TIMER_READ_SERIAL, 50, NULL);
            return 0;
        }

        case WM_TIMER:
            if (wParam == TIMER_READ_SERIAL && hSerial != INVALID_HANDLE_VALUE) {
                char rxBuf[1024];
                DWORD bytesRead = 0;
                if (ReadFile(hSerial, rxBuf, sizeof(rxBuf) - 1, &bytesRead, NULL)) {
                    if (bytesRead > 0) {
                        g_rxBytes += bytesRead;
                        rxBuf[bytesRead] = '\0';
                        AppendLogUtf8(rxBuf);
                        UpdateRightPanel(hwnd);
                    }
                } else {
                    AppendLogUtf8("[Локально] Потеряна связь с портом!\n");
                    DisconnectPort(hwnd);
                }
            }
            return 0;

        case WM_COMMAND: {
            int id = LOWORD(wParam);
            switch (id) {
                case ID_BTN_REFRESH: RefreshComPorts(); break;
                case ID_BTN_CONNECT:
                    if (hSerial == INVALID_HANDLE_VALUE) ConnectPort(hwnd);
                    else DisconnectPort(hwnd);
                    break;
                case ID_BTN_LOGIN:
                    SendCommand("3468#2550");
                    g_loggedIn = TRUE;
                    break;
                case ID_BTN_PUMP_ON:    SendCommand("/pump_on"); break;
                case ID_BTN_PUMP_OFF:   SendCommand("/pump_off"); break;
                case ID_BTN_LIGHT_ON:   SendCommand("/light_on"); break;
                case ID_BTN_LIGHT_OFF:  SendCommand("/light_off"); break;
                case ID_BTN_RELAY_TEST: SendCommand("/relay_test"); break;
                case ID_BTN_PARAMS:     SendCommand("/check_parametrs"); break;
                case ID_BTN_SAVE:       SendCommand("/save_params"); break;
                case ID_BTN_CONFIG:     SendCommand("/exit_on_config_mode"); break;
                case ID_BTN_REBOOT:     SendCommand("/reboot_system"); break;
                case ID_BTN_RESET:
                    if (hSerial == INVALID_HANDLE_VALUE) {
                        AppendLogUtf8("[Локально] Сначала подключитесь к порту!\n");
                    } else if (MessageBoxW(hwnd,
                        L"Сбросить все настройки Wi-Fi, VK и расписания до заводских?",
                        L"Подтверждение сброса ArtWat",
                        MB_YESNO | MB_ICONWARNING) == IDYES) {
                        SendCommand("/delete_system_data");
                        Sleep(100);
                        SendCommand("/agree");
                    }
                    break;
                case ID_BTN_SEND: {
                    wchar_t wCmd[256] = {0};
                    char utf8Cmd[512] = {0};
                    GetWindowTextW(hEditCustom, wCmd, 256);
                    if (wcslen(wCmd) > 0) {
                        WideCharToMultiByte(CP_UTF8, 0, wCmd, -1, utf8Cmd, sizeof(utf8Cmd), NULL, NULL);
                        SendCommand(utf8Cmd);
                    }
                    break;
                }
                case ID_BTN_CLEAR_LOG:
                    SetWindowTextW(hEditLog, L"");
                    break;
                case ID_BTN_SAVE_LOG:
                    SaveLogFile(hwnd);
                    break;
            }
            return 0;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);

            RECT rcClient;
            GetClientRect(hwnd, &rcClient);
            RECT leftRect = { 0, 0, PANEL_WIDTH, rcClient.bottom };
            HBRUSH hBg = (HBRUSH)(COLOR_WINDOW + 1);
            FillRect(hdc, &leftRect, hBg);

            RECT rightRect = { PANEL_WIDTH, 0, rcClient.right, rcClient.bottom };
            PaintRightPanel(hdc, &rightRect);

            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_SIZE: {
            // Адаптивная раскладка: журнал растягивается, нижние группы прижимаются к низу
            if (!hEditLog) break;
            RECT rc;
            GetClientRect(hwnd, &rc);
            int x0 = 12, w = PANEL_WIDTH - 24;
            const int sysTop = 502, sysH = 70, relayTop = 396, relayH = 100, logTop = 166;

            int sysY = (rc.bottom - 12 - sysH > sysTop) ? rc.bottom - 12 - sysH : sysTop;
            int delta = sysY - sysTop;
            int relayY = relayTop + delta;

            int logH = relayY - 8 - logTop;
            if (logH < 60) logH = 60;
            MoveWindow(hEditLog, x0, logTop, w, logH, TRUE);

            const int relayIds[] = { ID_BTN_PUMP_ON, ID_BTN_PUMP_OFF, ID_BTN_RELAY_TEST,
                                     ID_BTN_LIGHT_ON, ID_BTN_LIGHT_OFF, ID_BTN_PARAMS };
            for (int i = 0; i < (int)(sizeof(relayIds)/sizeof(relayIds[0])); i++) {
                HWND h = GetDlgItem(hwnd, relayIds[i]);
                if (h) { RECT r; GetWindowRect(h, &r); MapWindowPoints(NULL, hwnd, (POINT*)&r, 2);
                         MoveWindow(h, r.left, r.top + delta, r.right - r.left, r.bottom - r.top, TRUE); }
            }
            HWND hg = FindWindowExW(hwnd, NULL, L"BUTTON", L"Управление реле");
            if (hg) MoveWindow(hg, x0, relayY, w, relayH, TRUE);

            const int sysIds[] = { ID_BTN_SAVE, ID_BTN_CONFIG, ID_BTN_REBOOT, ID_BTN_RESET };
            for (int i = 0; i < (int)(sizeof(sysIds)/sizeof(sysIds[0])); i++) {
                HWND h = GetDlgItem(hwnd, sysIds[i]);
                if (h) { RECT r; GetWindowRect(h, &r); MapWindowPoints(NULL, hwnd, (POINT*)&r, 2);
                         MoveWindow(h, r.left, r.top + delta, r.right - r.left, r.bottom - r.top, TRUE); }
            }
            HWND hg2 = FindWindowExW(hwnd, NULL, L"BUTTON", L"Система и память");
            if (hg2) MoveWindow(hg2, x0, sysY, w, sysH, TRUE);

            UpdateRightPanel(hwnd);
            return 0;
        }

        case WM_GETMINMAXINFO: {
            MINMAXINFO* mmi = (MINMAXINFO*)lParam;
            mmi->ptMinTrackSize.x = WINDOW_W;
            mmi->ptMinTrackSize.y = 560;
            return 0;
        }

        case WM_DESTROY:
            if (g_hTooltip) { DestroyWindow(g_hTooltip); g_hTooltip = NULL; }
            KillTimer(hwnd, TIMER_READ_SERIAL);
            if (hSerial != INVALID_HANDLE_VALUE) CloseHandle(hSerial);
            if (g_logoBmp) DeleteObject(g_logoBmp);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, uMsg, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PWSTR pCmdLine, int nCmdShow) {
    (void)hPrevInstance; (void)pCmdLine;
    const wchar_t CLASS_NAME[] = L"ArtWatUtilityClass";

    // Иконка окна/панели задач из ресурса.
    // ВАЖНО: shell (проводник) и загрузчик берут ПЕРВУЮ иконку exe по ID, а не IDI_ICON1=101,
    // поэтому грузим её по MAKEINTRESOURCE(1) — так же, как это делает Windows для файла .exe.
    // Используем WNDCLASSEXW (не WNDCLASSW), чтобы задать ещё и hIconSm (маленькую иконку).
    HICON hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(1));
    if (!hIcon)
        hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_ICON1));

    WNDCLASSEXW wc = {0};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WindowProc;
    wc.hInstance     = hInstance;
    wc.lpszClassName = CLASS_NAME;
    wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.hIcon         = hIcon;   // большая иконка (Alt+Tab, панель задач)
    wc.hIconSm       = hIcon;   // маленькая иконка (заголовок окна)

    RegisterClassExW(&wc);

    RECT rc = {0, 0, WINDOW_W, WINDOW_H};
    // Окно можно менять по высоте: журнал растягивается в WM_SIZE
    DWORD dwStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_THICKFRAME;
    AdjustWindowRect(&rc, dwStyle, FALSE);

    HWND hwnd = CreateWindowExW(
        0, CLASS_NAME, L"ArtWat Control Utility (v" APP_VERSION L")",
        dwStyle,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        NULL, NULL, hInstance, NULL
    );

    // Явно ставим иконки окну (big + small) — берём ту же, что и для класса
    SendMessageW(hwnd, WM_SETICON, ICON_BIG,   (LPARAM)hIcon);
    SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)hIcon);

    ShowWindow(hwnd, nCmdShow);

    MSG msg = {0};
    while (GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}