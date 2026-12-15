#pragma once

#include <Tempest/Widget>
#include <Tempest/Texture2d>
#include <Tempest/Timer>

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

  protected:
    void paintEvent    (Tempest::PaintEvent& e);
    void mouseDownEvent(Tempest::MouseEvent& e);

  private:
    void drawPlayer(Tempest::Painter& p, const Tempest::Rect& page);
    void drawFog   (Tempest::Painter& p, const Tempest::Rect& page);
    void updateFog ();

    DocumentMenu::Show        document;
    const KeyCodec&           keycodec;
    const Tempest::Texture2d* cursor = nullptr;
    bool                      active = false;

    Tempest::Texture2d        fogTex;
    float                     fogUv[4] = {}; // page edges in texels of fogTex: left, top, right, bottom
    uint64_t                  fogRevision = 0;
    bool                      fogValid    = false;
  };

