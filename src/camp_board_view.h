#pragma once
#ifndef CATA_SRC_CAMP_BOARD_VIEW_H
#define CATA_SRC_CAMP_BOARD_VIEW_H

#include <array>
#include <optional>
#include <string>
#include <vector>

#include "camp_board_model.h"
#include "character_id.h"
#include "color.h"
#include "cursesdef.h"
#include "input_context.h"
#include "point.h"
#include "ui_manager.h"

namespace camp_board
{

struct hit {
    point start;
    int width = 0;
    std::string action;
    std::string key;
    character_id worker;
};

class board_window
{
    public:
        input_context keys{ "FACTIONS" };
        catacurses::window win;
        tab page = tab::overview;
        content data;
        std::array<cursor, tab_count> tabs;
        character_id worker;
        int page_size = 1;
        std::vector<hit> targets;
        point info;

        board_window();
        void show();
        std::string pointer_action( const std::string &event, const std::optional<point> &pos );
        void cancel_press();
        void hide();
        bool fits() const {
            return bottom - top >= 11 && w >= 45;
        }
        rows choices( mission_kind kind, bool returning ) const;
        void select_tab( tab next );
        void change_worker( int delta );
        void refresh();
        cursor &focus();
        const row *selected() const;
        int column() const;
        bool select( const std::string &key );
        std::string description() const;
    private:
        std::optional<ui_adaptor> ui;
        std::optional<hit> pressed;
        void resize();
        void draw();
        int w = 0;
        int h = 0;
        int top = 0;
        int bottom = 0;
        void text( point pos, int width, nc_color color, const std::string &value ) const;
        void bar( point pos, int width, nc_color color ) const;
        void rule( point pos, int width ) const;
        void box( point pos, int width, int height, const std::string &heading ) const;
        void header();
        void footer();
        void picture( point pos, int width, int height ) const;
        void overview();
        void grid();
        void list();
        void details( point pos, int width, int height );
};
} // namespace camp_board

#endif // CATA_SRC_CAMP_BOARD_VIEW_H
