#include "Screens.h"
#include "Sys.h"
#include "Theme.h"
#include "Ui.h"
#include "Pager.h"

#include "App/Registry.h"
#include "App/Targets.h"
#include "App/Net.h"

#include <boardstuff.h>

// Everything the panel has heard announce itself, as cards: the device's name
// (its address when it has none), the address underneath, an online dot, how
// long ago it was heard from and the role it is bound to. Online devices come
// first, then by name, so the order does not shuffle while paging. Tapping a card
// opens the device, where its resources, the role binding, reboot/delete and
// the info queries live.
//
// Six reusable rows, moved through the registry by swiping or the Prev/Next
// buttons -- not one row per device. The list used to build a row for every
// device it could and stop when the heap ran short, which looked exactly like
// devices missing from the network.

namespace
{
    // Landscape has the width for two columns of three; portrait stacks five. Three lines
    // a card (name, address, age), so the card is tall enough for them not to touch.
    constexpr int Columns = UI_LANDSCAPE ? 2 : 1;
    constexpr int RowsPerPage = UI_LANDSCAPE ? 6 : 5;
    constexpr lv_coord_t RowH = 72;
    constexpr lv_coord_t RowW = (UI_CARD_W - (Columns - 1) * UI_GUTTER) / Columns;

    struct DeviceRow
    {
        lv_obj_t *root;
        lv_obj_t *dot;
        lv_obj_t *name;
        lv_obj_t *address; // second line: the address, or "No name set"
        lv_obj_t *age;     // third line: how long ago it was heard
        lv_obj_t *badge;   // top right: the role it is bound to
    };

    lv_obj_t *page = nullptr;
    lv_obj_t *emptyLabel = nullptr;
    lv_obj_t *pagerRow = nullptr;
    lv_obj_t *previousButton = nullptr;
    lv_obj_t *nextButton = nullptr;
    lv_obj_t *pageLabel = nullptr;
    DeviceRow rows[RowsPerPage];
    int firstIndex = 0;

    // The table in display order: indexes into the registry, online first, then by name.
    uint8_t order[REGISTRY_MAX_DEVICES];
    int orderCount = 0;

    char lowerAscii(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

    /// Negative when a sorts before b: online first, then the title ignoring case, then the address.
    int compareDevices(const DeviceEntry &a, const DeviceEntry &b)
    {
        if (a.online != b.online)
        {
            return a.online ? -1 : 1;
        }
        const std::string &ta = Registry_title(a);
        const std::string &tb = Registry_title(b);
        const size_t n = ta.size() < tb.size() ? ta.size() : tb.size();
        for (size_t i = 0; i < n; ++i)
        {
            const char ca = lowerAscii(ta[i]);
            const char cb = lowerAscii(tb[i]);
            if (ca != cb)
            {
                return ca < cb ? -1 : 1;
            }
        }
        if (ta.size() != tb.size())
        {
            return ta.size() < tb.size() ? -1 : 1;
        }
        return a.name.compare(b.name);
    }

    /// Rebuild `order` from the registry (at most 32 entries, so an insertion sort).
    void buildOrder()
    {
        orderCount = 0;
        const int count = Registry_deviceCount();
        for (int i = 0; i < count && orderCount < REGISTRY_MAX_DEVICES; ++i)
        {
            const DeviceEntry *entry = Registry_device(i);
            if (!entry)
            {
                continue;
            }
            int at = orderCount;
            while (at > 0 && compareDevices(*entry, *Registry_device(order[at - 1])) < 0)
            {
                order[at] = order[at - 1];
                --at;
            }
            order[at] = (uint8_t)i;
            ++orderCount;
        }
    }

    const DeviceEntry *deviceAtPosition(int position)
    {
        return (position >= 0 && position < orderCount) ? Registry_device(order[position]) : nullptr;
    }

    void setButtonEnabled(lv_obj_t *button, bool enabled)
    {
        if (enabled)
        {
            lv_obj_clear_state(button, LV_STATE_DISABLED);
        }
        else
        {
            lv_obj_add_state(button, LV_STATE_DISABLED);
        }
    }

    void onRowClicked(lv_event_t *event)
    {
        if (Pager_justSwiped())
        {
            return;
        }
        const int slot = (int)(intptr_t)lv_event_get_user_data(event);
        buildOrder();
        const DeviceEntry *entry = deviceAtPosition(firstIndex + slot);
        if (!entry)
        {
            return;
        }
        // Copied first: opening the page releases this one's rows, and a row's
        // own click handler is the caller.
        const std::string name = entry->name;
        ScreenDevice_open(name);
        Ui_show(UI_PAGE_DEVICE_DETAIL);
    }

    void previousPage()
    {
        if (firstIndex >= RowsPerPage)
        {
            firstIndex -= RowsPerPage;
            Ui_markDirty();
        }
    }

    void nextPage()
    {
        if (firstIndex + RowsPerPage < orderCount)
        {
            firstIndex += RowsPerPage;
            Ui_markDirty();
        }
    }

    void onPreviousClicked(lv_event_t *) { previousPage(); }
    void onNextClicked(lv_event_t *) { nextPage(); }

    /// Build one of the reusable rows if it does not exist yet. False when the
    /// heap is too tight right now; the next refresh retries.
    bool ensureRow(int slot)
    {
        DeviceRow &row = rows[slot];
        if (row.root)
        {
            return true;
        }
        if (!Ui_canAllocateRow())
        {
            return false;
        }

        row.root = lv_obj_create(page);
        // After the pager row and the empty label, in slot order.
        lv_obj_move_to_index(row.root, slot + 2);
        lv_obj_remove_style_all(row.root);
        lv_obj_set_size(row.root, RowW, RowH);
        lv_obj_set_style_bg_color(row.root, UI_COL_SURFACE, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(row.root, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_color(row.root, UI_COL_SURFACE_ALT, LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_radius(row.root, 10, LV_PART_MAIN);
        lv_obj_set_style_pad_hor(row.root, 10, LV_PART_MAIN);
        lv_obj_clear_flag(row.root, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(row.root, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row.root, onRowClicked, LV_EVENT_CLICKED, (void *)(intptr_t)slot);

        row.dot = lv_obj_create(row.root);
        lv_obj_remove_style_all(row.dot);
        // Purely an indicator. lv_obj_create makes it clickable by default,
        // which would swallow a tap on it instead of opening the row.
        lv_obj_clear_flag(row.dot, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(row.dot, 10, 10);
        lv_obj_set_style_radius(row.dot, LV_RADIUS_CIRCLE, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(row.dot, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_align(row.dot, LV_ALIGN_LEFT_MID, 0, 0);

        // Name on top with the role chip at its right, the address in the middle, the age at the bottom.
        constexpr lv_coord_t TextX = 20;
        constexpr lv_coord_t ChipW = 74;
        row.name = Theme_label(row.root, "", &lv_font_montserrat_16, UI_COL_TEXT);
        lv_label_set_long_mode(row.name, LV_LABEL_LONG_DOT);
        lv_obj_set_width(row.name, RowW - TextX - 10 - ChipW);
        lv_obj_align(row.name, LV_ALIGN_TOP_LEFT, TextX, 8);

        row.address = Theme_label(row.root, "", &lv_font_montserrat_14, UI_COL_TEXT_FAINT);
        lv_label_set_long_mode(row.address, LV_LABEL_LONG_DOT);
        lv_obj_set_width(row.address, RowW - TextX - 10);
        lv_obj_align(row.address, LV_ALIGN_TOP_LEFT, TextX, 30);

        row.age = Theme_label(row.root, "", &lv_font_montserrat_14, UI_COL_TEXT_DIM);
        lv_label_set_long_mode(row.age, LV_LABEL_LONG_DOT);
        lv_obj_set_width(row.age, RowW - TextX - 10);
        lv_obj_align(row.age, LV_ALIGN_TOP_LEFT, TextX, 47);

        row.badge = Theme_chip(row.root);
        lv_obj_align(row.badge, LV_ALIGN_TOP_RIGHT, 0, 6);

        lv_obj_add_flag(row.root, LV_OBJ_FLAG_HIDDEN);
        return true;
    }
}

lv_obj_t *ScreenDevices_create(lv_obj_t *parent)
{
    page = lv_obj_create(parent);
    Theme_plainContainer(page);
    lv_obj_set_size(page, LV_PCT(100), LV_PCT(100));
    // Wrapping rows: the pager row and the empty label are full width, so each
    // takes a line of its own, and the device rows fill `Columns` to a line.
    lv_obj_set_flex_flow(page, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(page, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_all(page, UI_GUTTER, LV_PART_MAIN);
    lv_obj_set_style_pad_row(page, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_column(page, UI_GUTTER, LV_PART_MAIN);

    // The pager row exists for the life of the UI; only the rows are released
    // and rebuilt as the screen is used.
    pagerRow = Theme_row(page, UI_CARD_W, 34);
    previousButton = Theme_button(pagerRow, LV_SYMBOL_LEFT "  Prev", 88, 32);
    lv_obj_add_event_cb(previousButton, onPreviousClicked, LV_EVENT_CLICKED, nullptr);
    pageLabel = Theme_label(pagerRow, "", &lv_font_montserrat_14, UI_COL_TEXT_DIM);
    nextButton = Theme_button(pagerRow, "Next  " LV_SYMBOL_RIGHT, 88, 32);
    lv_obj_add_event_cb(nextButton, onNextClicked, LV_EVENT_CLICKED, nullptr);

    emptyLabel = Theme_label(page, "Listening for devices...", &lv_font_montserrat_14, UI_COL_TEXT_DIM);
    lv_obj_set_width(emptyLabel, UI_CARD_W);
    lv_obj_set_style_text_align(emptyLabel, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);

    static const SwipeHandlers swipe = {nextPage, previousPage};
    Pager_onSwipe(page, &swipe);

    // Rows are built on demand in the refresh below, not here: at this point
    // WiFi has not started, and committing a screenful of widgets now is what
    // starves the network stack later.
    return page;
}

void ScreenDevices_release()
{
    // Safe even when called from a row's own click handler (opening the detail
    // page leaves this one): LVGL 8.3 marks an event whose target is deleted
    // and resets the input device, so nothing touches the row afterwards.
    for (int i = 0; i < RowsPerPage; ++i)
    {
        if (rows[i].root)
        {
            lv_obj_del(rows[i].root);
            rows[i] = DeviceRow();
        }
    }
}

void ScreenDevices_refresh()
{
    buildOrder();
    const int count = orderCount;

    // Keep the page valid if devices disappear (a deleted device).
    if (count == 0)
    {
        firstIndex = 0;
    }
    else if (firstIndex >= count)
    {
        firstIndex = ((count - 1) / RowsPerPage) * RowsPerPage;
    }

    int shown = 0;
    for (int slot = 0; slot < RowsPerPage; ++slot)
    {
        DeviceRow &row = rows[slot];
        const DeviceEntry *entry = deviceAtPosition(firstIndex + slot);

        if (!entry)
        {
            if (row.root)
            {
                lv_obj_add_flag(row.root, LV_OBJ_FLAG_HIDDEN);
            }
            continue;
        }
        if (!ensureRow(slot))
        {
            continue;
        }
        ++shown;
        lv_obj_clear_flag(row.root, LV_OBJ_FLAG_HIDDEN);

        lv_obj_set_style_bg_color(row.dot, entry->online ? UI_COL_OK : UI_COL_DANGER, LV_PART_MAIN);
        // The name when it has one, otherwise the address; the address always sits underneath so
        // two devices called the same still tell apart ("No name set" says why the top line is it).
        Theme_setText(row.name, Registry_title(*entry).c_str());
        Theme_setText(row.address, entry->label.empty() ? "No name set" : entry->name.c_str());

        char age[24];
        Ui_formatAge(entry->lastSeen, age, sizeof(age));
        Theme_setText(row.age, age);

        const int role = Targets_slotOf(entry->name);
        if (role >= 0)
        {
            Theme_chipSet(row.badge, Targets_label((TargetSlot)role), UI_COL_ACCENT);
            lv_obj_clear_flag(row.badge, LV_OBJ_FLAG_HIDDEN);
        }
        else
        {
            lv_obj_add_flag(row.badge, LV_OBJ_FLAG_HIDDEN);
        }
    }

    if (count == 0)
    {
        Theme_setText(emptyLabel, "Listening for devices...");
        lv_obj_clear_flag(emptyLabel, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(pagerRow, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    lv_obj_clear_flag(pagerRow, LV_OBJ_FLAG_HIDDEN);
    const int expected = (count - firstIndex < RowsPerPage) ? count - firstIndex : RowsPerPage;
    if (shown < expected)
    {
        Theme_setText(emptyLabel, "Not enough memory to draw this page yet.");
        lv_obj_clear_flag(emptyLabel, LV_OBJ_FLAG_HIDDEN);
    }
    else
    {
        lv_obj_add_flag(emptyLabel, LV_OBJ_FLAG_HIDDEN);
    }

    // "Page 1 of 2 - 12 devices": where you are and how much there is.
    const int pages = (count + RowsPerPage - 1) / RowsPerPage;
    char position[40];
    snprintf(position, sizeof(position), "Page %d of %d  -  %d %s", firstIndex / RowsPerPage + 1, pages,
             count, count == 1 ? "device" : "devices");
    Theme_setText(pageLabel, position);
    setButtonEnabled(previousButton, firstIndex > 0);
    setButtonEnabled(nextButton, firstIndex + RowsPerPage < count);
}
