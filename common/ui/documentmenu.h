#pragma once

#include <Tempest/Widget>
#include <Tempest/Texture2d>
#include <Tempest/Timer>

#include "game/mappins.h"

class KeyCodec;

class DocumentMenu : public Tempest::Widget {
  public:
    DocumentMenu(const KeyCodec& key);

    enum Flags : uint8_t {
      F_None,
      F_Margin=1,
      F_Backgr=2,
      F_Font  =4
      };

    struct Page {
      std::string     img;
      std::string     text;
      std::string     font;
      Tempest::Margin margins;
      Flags           flg=F_None;
      };

    // TODO: set default values for these
    struct Show {
      std::vector<Page> pages;
      std::string       font;
      Tempest::Margin   margins;
      std::string       img;
      // map
      bool              showPlayer=false;
      Tempest::Rect     wbounds;
      bool              mapView   =false;
      bool              fog       =false;
      std::vector<Tempest::Rect> fogRegions; // world x/z rectangles shown despite the fog (partial map items)
      };

    void show(const Show& doc);
    bool isActive() const { return active; }
    void close();
    void tick(uint64_t dt);

    void keyDownEvent(Tempest::KeyEvent &e);
    void keyUpEvent  (Tempest::KeyEvent &e);

    // own map pins (T2c): shown on map documents of the hero's world (showPlayer and world bounds)
    bool hasPins() const;

    struct PinUiState {
      int  hover    = -1;
      int  selected = -1;
      bool picker   = false;
      bool editing  = false;
      // picker cells as fractions of the first page (u, v), for map_click
      std::vector<std::pair<std::string, Tempest::PointF>> cells;
      };
    // Debug interface (map_click): a pointer event at a fraction of the first page, through the same
    // code as the mouse. button: ButtonLeft / ButtonRight, ButtonNone = move only (hover).
    bool       pointerAt(float u, float v, Tempest::Event::MouseButton button);
    PinUiState pinUiState() const;

  protected:
    void paintEvent    (Tempest::PaintEvent& e);
    void mouseDownEvent(Tempest::MouseEvent& e);
    void mouseMoveEvent(Tempest::MouseEvent& e);

  private:
    struct PageRect {
      const Page*               page = nullptr;
      const Tempest::Texture2d* back = nullptr;
      Tempest::Rect             rect;
      };

    // picker cells: one per pin type, then label and delete
    static constexpr int PickerLabel  = int(MapPins::Type::Count);
    static constexpr int PickerDelete = PickerLabel + 1;
    static constexpr int PickerCells  = PickerDelete + 1;

    auto pageLayout() const -> std::vector<PageRect>;

    void drawPlayer(Tempest::Painter& p, const Tempest::Rect& page);
    void drawFog   (Tempest::Painter& p, const Tempest::Rect& page);
    void updateFog ();

    MapPins* pinStore() const;
    bool     pinPos(const Tempest::Rect& page, const MapPins::Pin& pin, Tempest::PointF& out) const;
    int      pinAt(const Tempest::Point& pos, int* page = nullptr) const;
    bool     pickerLayout(Tempest::Rect& panel, int& cell) const;
    int      pickerCellAt(const Tempest::Point& pos) const;
    float    pinRadius() const;
    void     syncPins();
    void     resetPinUi();
    void     markPinsChanged();
    bool     pinPress(const Tempest::Point& pos, Tempest::Event::MouseButton button);
    void     pinHover(const Tempest::Point& pos);
    void     pickCell(int cell);
    void     removePin(int index);
    void     startLabelEdit();
    void     commitLabelEdit();
    bool     labelKey(Tempest::KeyEvent& e);

    void drawPins   (Tempest::Painter& p, const Tempest::Rect& page);
    void drawPinIcon(Tempest::Painter& p, float cx, float cy, float r, MapPins::Type type, bool highlight) const;
    void drawPicker (Tempest::Painter& p);
    void drawTooltip(Tempest::Painter& p);

    DocumentMenu::Show        document;
    const KeyCodec&           keycodec;
    const Tempest::Texture2d* cursor = nullptr;
    bool                      active = false;

    Tempest::Texture2d        fogTex;
    float                     fogUv[4] = {}; // page edges in texels of fogTex: left, top, right, bottom
    uint64_t                  fogRevision = 0;
    bool                      fogValid    = false;

    std::string               pinWorld;          // world of the hero when the document opened, empty = no pins
    uint64_t                  pinRevision  = 0;  // store revision the pin UI state belongs to
    int                       hoverPin     = -1;
    int                       selectedPin  = -1; // pin the picker belongs to
    int                       pickerPage   = 0;
    int                       pickerHover  = -1;
    bool                      pickerOpen   = false;
    bool                      editingLabel = false;
    std::string               editText;          // UTF-8
    MapPins::Type             lastType     = MapPins::Type::Note;
    Tempest::Point            mousePos;
  };

