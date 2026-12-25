#pragma once

// How TheUmbrella looks: a page of a 1930s newspaper, with its umbrella as the engraving and the X-ray as a photographic
// plate. Colours, sizes, lettering and every drawn part are here; what the panel does is in UmbrellaView.h.
#include "UmbrellaCapture.h"
#include "MdawAssets.h"

namespace umbrella::look
{
    inline const juce::Colour paper { 0xffe9dcc0 }, sheet { 0xfff6ecd6 }, ink { 0xff2a211a }, soft { 0xff5d4f40 }, rule { 0xffa8977a },
                              green { 0xff465034 }, deep { 0xff333b26 }, yellow { 0xffefb83c }, red { 0xff9c2f1b }, wood { 0xff8a5a30 },
                              plate { 0xff171c1b }, glow { 0xfff3ead4 }, haze { 0xffa9b0a4 };
    // the layers' colours on the plate, told apart by color-blind eyes too (checked), and always numbered as well
    inline const std::array<juce::Colour, kMaxLayers> layers { juce::Colour (0xffd9582f), juce::Colour (0xff2f97bd), juce::Colour (0xffb08a1e),
                                                               juce::Colour (0xffa678dc), juce::Colour (0xff4f9f55), juce::Colour (0xffdd6f9c),
                                                               juce::Colour (0xffbcc93c), juce::Colour (0xff5f6fe0) };
    inline constexpr int kWidth = 1160, kHeight = 700, kHead = 82, kFoot = 84, kMargin = 26, kLeft = 272, kRight = 280;

    inline juce::Font text (float size, bool bold = false)
    {
        static const auto plain = juce::Typeface::createSystemTypefaceFor (MdawAssets::ZillaSlabMedium_ttf, (size_t) MdawAssets::ZillaSlabMedium_ttfSize);
        static const auto strong = juce::Typeface::createSystemTypefaceFor (MdawAssets::ZillaSlabBold_ttf, (size_t) MdawAssets::ZillaSlabBold_ttfSize);
        return juce::Font (juce::FontOptions (bold ? strong : plain).withHeight (size * 1.12f));
    }
    inline juce::Font title (float size)
    {
        static const auto face = juce::Typeface::createSystemTypefaceFor (MdawAssets::Limelight_ttf, (size_t) MdawAssets::Limelight_ttfSize);
        return juce::Font (juce::FontOptions (face).withHeight (size));
    }

    // the Umberfield Audio mark, on a 1024 x 1024 square
    inline constexpr const char* emblemPath =
            "M282 331L282 582L283 583L285 602L286 603L287 613L292 631L294 634L295 639L304 659L304 661L306 663L311 674L334 707L353 727L387 754L403 762L405 764L407 7"
            "64L413 767L415 769L417 769L422 772L432 775L435 777L464 785L479 787L480 788L486 788L487 789L536 789L537 788L543 788L544 787L559 785L560 784L571 782L575"
            " 780L578 780L582 778L585 778L591 775L601 772L614 765L618 764L620 762L636 754L647 746L658 736L670 727L683 714L701 691L719 661L719 659L722 654L722 652L7"
            "32 628L732 625L736 613L738 597L739 596L739 590L740 589L740 583L741 582L741 572L742 571L742 331L622 331L622 557L621 558L621 568L620 569L620 576L619 577"
            "L617 591L612 602L612 604L609 609L609 611L597 629L585 641L580 644L571 652L564 656L562 656L558 659L541 665L529 667L528 668L523 668L522 669L501 669L500 6"
            "68L490 667L472 662L467 659L463 658L459 655L455 654L438 641L426 629L414 611L414 609L407 594L405 587L404 577L403 576L403 568L402 567L402 331zM74 58L61 7"
            "2L50 82L39 99L36 106L34 119L32 123L30 135L29 136L29 142L28 143L28 149L27 150L27 161L26 162L26 179L25 180L25 188L24 189L25 208L26 209L26 215L27 216L27 "
            "224L26 225L27 280L23 293L23 305L22 306L22 311L21 312L20 321L19 322L18 339L19 340L19 346L21 351L23 366L25 372L25 378L26 379L26 383L28 389L28 402L24 415"
            "L22 431L21 432L21 450L22 451L22 457L23 458L25 487L26 488L26 496L27 497L26 526L27 527L27 549L28 550L28 558L29 559L29 568L28 569L27 590L21 610L21 632L22"
            " 633L23 647L24 648L24 683L25 684L25 727L24 728L24 737L23 738L23 744L22 745L22 770L23 771L24 784L25 785L25 789L26 790L26 794L28 800L30 894L36 909L38 91"
            "1L46 927L54 938L59 950L80 972L89 977L101 981L110 986L116 988L127 989L128 990L131 990L136 992L141 992L142 993L164 994L165 995L177 997L186 1000L190 1000"
            "L191 1001L203 1001L204 1002L220 1001L230 998L245 998L246 999L274 999L275 998L284 998L285 999L304 1000L305 1001L310 1001L317 1003L332 1003L333 1002L387"
            " 1002L388 1001L397 1001L398 1000L405 1000L406 999L420 998L421 997L445 997L446 998L450 998L456 1000L470 1000L471 1001L477 1001L478 1002L490 1003L491 10"
            "04L508 1004L515 1002L560 1003L561 1002L567 1002L573 1000L588 999L589 998L606 998L607 999L629 1000L630 999L638 999L639 998L648 997L649 996L664 996L665 "
            "995L699 995L700 996L709 996L710 997L713 996L721 996L722 995L734 995L740 997L766 998L767 999L774 999L775 998L804 998L811 1000L826 1000L832 998L842 998L"
            "843 997L853 997L854 996L881 997L895 993L910 985L931 969L947 960L972 937L986 917L998 890L1000 880L1001 879L1001 818L1000 817L1000 812L998 806L998 797L9"
            "97 796L997 765L998 764L998 750L999 749L999 729L1000 728L1000 722L1001 721L1001 717L1003 711L1005 684L1004 683L1004 678L1003 677L1001 666L999 662L999 6"
            "59L997 655L996 645L995 644L996 609L995 608L995 588L994 587L995 571L997 565L997 546L998 545L998 540L1000 535L1002 511L1003 510L1003 495L1002 494L1002 4"
            "89L998 478L997 469L996 468L996 457L997 456L997 416L998 415L998 409L1000 404L1000 390L999 389L999 377L1001 371L1000 339L1001 338L1001 331L1002 330L1002"
            " 310L1001 309L1001 299L1000 298L1000 280L1001 279L1002 248L1001 247L1001 241L1000 240L999 230L998 229L998 211L999 210L999 204L1000 203L1000 185L999 18"
            "4L998 174L994 160L994 127L991 121L988 112L987 105L983 94L980 89L968 77L947 62L934 51L931 50L926 46L913 39L911 39L906 36L904 36L888 29L876 27L875 26L85"
            "9 25L858 24L811 24L810 23L802 23L801 22L794 22L793 21L786 21L785 20L756 20L755 21L745 21L744 22L720 22L719 23L704 23L703 24L690 23L689 22L681 22L680 2"
            "1L610 21L609 20L586 21L585 20L576 20L575 21L570 21L563 23L543 23L536 25L497 25L496 26L488 26L487 25L482 25L473 22L459 22L458 23L444 24L443 25L394 25L3"
            "93 26L387 26L386 27L372 27L371 26L353 27L352 26L346 26L339 24L304 24L297 22L263 22L262 23L254 23L253 24L246 24L245 25L229 25L228 24L203 23L202 22L197 "
            "22L190 20L182 20L181 19L167 19L166 20L160 20L159 21L130 26L119 30L109 35L98 43L84 50zM491 59L532 59L537 65L541 73L560 92L585 109L602 118L618 129L665 1"
            "56L671 161L698 178L702 182L716 192L755 230L781 263L790 279L797 289L802 300L804 302L807 308L807 310L813 321L816 332L820 339L822 349L825 356L826 367L827"
            " 368L827 372L829 376L830 386L831 387L832 400L836 414L836 420L837 421L839 440L840 441L840 453L841 454L841 466L842 467L842 493L843 494L843 621L842 622L8"
            "41 668L839 675L839 688L838 689L837 701L835 708L832 734L829 743L827 756L823 767L818 776L817 782L804 806L802 808L797 819L795 821L785 843L784 849L782 851"
            "L241 851L239 849L238 843L228 821L226 819L221 808L219 806L206 782L205 776L198 762L195 752L194 743L191 734L188 708L187 707L186 695L184 688L184 675L182 6"
            "68L182 655L181 654L181 467L182 466L183 441L184 440L185 427L187 420L187 414L191 400L193 381L196 372L198 356L201 349L203 339L207 332L210 321L226 289L233"
            " 279L242 263L268 230L307 192L335 171L343 167L366 151L378 145L388 138L405 129L421 118L438 109L463 92L482 73L486 65z"
        ;

    inline void emblem (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c)
    {
        static const auto mark = juce::Drawable::parseSVGPath (emblemPath);
        g.setColour (c);
        g.fillPath (mark, mark.getTransformToScaleToFit (r, true));
    }

    // ---- printed things ----
    inline void doubleRule (juce::Graphics& g, float x, float y, float w) { g.setColour (ink); g.fillRect (x, y, w, 3.0f); g.fillRect (x, y + 5.0f, w, 1.0f); }

    // newsprint: a little speckle, always the same
    inline juce::Image newsprint (int w, int h)
    {
        juce::Image im (juce::Image::RGB, w, h, false);
        juce::Graphics g (im);
        g.fillAll (paper);
        juce::Random rng (1936);
        for (int i = 0; i < w * h / 170; ++i)
        {
            g.setColour ((rng.nextInt (3) == 0 ? sheet : wood).withAlpha (0.05f + 0.13f * rng.nextFloat()));
            const float s = 0.6f + 1.3f * rng.nextFloat();
            g.fillEllipse (rng.nextFloat() * (float) w, rng.nextFloat() * (float) h, s, s);
        }
        return im;
    }

    // the engraving: an umbrella in the rain, its eight panels the eight octaves. Drawn in a 560 x 430 space.
    inline void engraving (juce::Graphics& g, juce::Rectangle<float> area, const Bands& bands)
    {
        juce::Graphics::ScopedSaveState keep (g);
        g.addTransform (juce::RectanglePlacement (juce::RectanglePlacement::centred).getTransformToFit ({ 0, 0, 560, 424 }, area));
        const float cx = 280, top = 52, by = 292;
        const bool known = bands != Bands {};
        // rain, but not under the canopy
        juce::Random rng (57);
        g.setColour (ink.withAlpha (0.34f));
        for (int i = 0; i < 260; ++i)
        {
            const float x = 14 + rng.nextFloat() * 540, y = rng.nextFloat() * 412, l = 8 + 13 * rng.nextFloat();
            if (x > 26 && x < 546 && y > 268) continue;
            const float d = (x - cx) / 252, roof = d * d < 1 ? by - 240 * std::sqrt (1 - d * d) : 500.0f;
            if (y + l > roof - 8) continue;
            g.drawLine (x, y, x - l * 0.28f, y + l, 1.1f);
        }
        // the pole and the handle, behind the scallops
        juce::Path pole; pole.startNewSubPath (cx, by - 26); pole.lineTo (cx, 378); pole.addCentredArc (cx + 26, 378, 26, 26, 0, -juce::MathConstants<float>::halfPi, -3 * juce::MathConstants<float>::halfPi); pole.lineTo (cx + 52, 364);
        const auto curved = juce::PathStrokeType::curved; const auto round = juce::PathStrokeType::rounded;
        g.setColour (ink); g.strokePath (pole, juce::PathStrokeType (15.0f, curved, round));
        g.setColour (wood); g.strokePath (pole, juce::PathStrokeType (9.5f, curved, round));
        g.setColour (yellow); g.strokePath (pole, juce::PathStrokeType (2.0f, curved, round), juce::AffineTransform::translation (-2.2f, -0.6f));

        for (int i = 0; i < 8; ++i)
        {
            const float a = 40.0f + 60.0f * (float) i, b = a + 60, da = a - cx, db = b - cx;
            auto panel = [&] (float t)   // the panel, shrunk towards the top by t
            {
                juce::Path p;
                auto X = [&] (float x) { return cx + (x - cx) * t; }; auto Y = [&] (float y) { return top + (y - top) * t; };
                p.startNewSubPath (cx, top);
                p.cubicTo (X (cx + da * 0.62f), Y (top), X (a), Y (top + 96), X (a), Y (by));
                p.quadraticTo (X ((a + b) / 2), Y (by - 30), X (b), Y (by));
                p.cubicTo (X (b), Y (top + 96), X (cx + db * 0.62f), Y (top), cx, top);
                p.closeSubPath();
                return p;
            };
            const auto whole = panel (1.0f);
            const float level = known ? bands[(size_t) i] : 0.0f;
            g.setColour (known ? green.interpolatedWith (yellow, 0.12f + 0.88f * level) : (i % 2 == 0 ? green : sheet));
            g.fillPath (whole);
            {
                // the engraver's lines follow the ribs, closer and heavier on the side away from the light
                juce::Graphics::ScopedSaveState clip (g);
                g.reduceClipRegion (whole);
                const float shade = 0.25f + 0.75f * (float) i / 7.0f;
                g.setColour (ink.withAlpha (0.8f));
                for (int k = 1; k < 13; ++k)
                {
                    const float u = std::pow ((float) k / 13.0f, 1.5f - 0.7f * shade), e = b - (b - a) * u, de = e - cx, w = (0.3f + 1.5f * shade) * (1.0f - u);
                    if (w < 0.3f) continue;
                    juce::Path line; line.startNewSubPath (cx, top); line.cubicTo (cx + de * 0.62f, top, e, top + 96, e, by);
                    g.strokePath (line, juce::PathStrokeType (w));
                }
            }
            g.setColour (ink); g.strokePath (whole, juce::PathStrokeType (3.2f, curved, round));
            g.fillEllipse (a - 3.5f, by - 1.5f, 7, 7); g.fillEllipse (b - 3.5f, by - 1.5f, 7, 7);
            g.setColour (soft); g.setFont (text (14.5f, true));
            g.drawText (kBandNames[(size_t) i], juce::Rectangle<float> (a, by + 10, 60, 18), juce::Justification::centred);
        }
        g.setColour (ink);
        juce::Path tip; tip.addTriangle (cx - 5, top + 2, cx + 5, top + 2, cx, 18); g.fillPath (tip);
        g.fillEllipse (cx - 7, top - 5, 14, 9);
    }

    // a layer's number in its colour
    inline void disc (juce::Graphics& g, juce::Rectangle<float> r, size_t index, bool on, juce::Colour outline = ink)
    {
        g.setColour (on ? layers[index % layers.size()] : rule); g.fillEllipse (r);
        g.setColour (outline); g.drawEllipse (r.reduced (0.7f), 1.4f);
        g.setColour (on ? juce::Colours::white : sheet); g.setFont (text (r.getHeight() * 0.64f, true));
        g.drawText (juce::String (index + 1), r, juce::Justification::centred);
    }

    // the ring: a round Persian rug from above with the amp in the middle, and a mic at each of its eight spots
    enum class Spot { later, now, done };
    inline void rug (juce::Graphics& g, juce::Rectangle<float> area, const std::array<Spot, ring::kSpots>& spots)
    {
        const auto c = area.getCentre();
        constexpr float R = 142.0f, pi = juce::MathConstants<float>::pi;
        const auto cream = sheet, dark = red.darker (0.55f);
        auto round = [&] (float r) { return juce::Rectangle<float> (2 * r, 2 * r).withCentre (c); };
        auto turned = [&] (float turn) { return juce::AffineTransform::rotation (turn).translated (c.x, c.y); };   // up is outwards
        // the fringe, then the borders from the outside in
        g.setColour (soft);
        for (int i = 0; i < 150; ++i) { juce::Path p; p.startNewSubPath (0, -R); p.lineTo (i % 2 == 0 ? 1.2f : -1.2f, -R - 7); g.strokePath (p, juce::PathStrokeType (1.1f), turned (2 * pi * (float) i / 150)); }
        const std::pair<float, juce::Colour> bands[] { { R, ink }, { R - 1.5f, dark }, { R - 7, yellow }, { R - 9.5f, green }, { R - 32, yellow }, { R - 34.5f, red } };
        for (auto& [r, col] : bands) { g.setColour (col); g.fillEllipse (round (r)); }
        for (int i = 0; i < 24; ++i)   // a border of palmettes and rosettes
        {
            const auto t = turned (2 * pi * (float) i / 24); const float m = R - 20.7f;
            if (i % 2 == 0)
            {
                juce::Path p; p.startNewSubPath (0, -m - 8); p.cubicTo (9, -m - 5, 8, -m + 6, 0, -m + 8); p.cubicTo (-8, -m + 6, -9, -m - 5, 0, -m - 8);
                g.setColour (cream); g.fillPath (p, t); juce::Path q; q.addEllipse (-2.6f, -m - 3.6f, 5.2f, 7.2f); g.setColour (red); g.fillPath (q, t);
            }
            else { juce::Path p; for (int k = 0; k < 6; ++k) p.addEllipse (-1.8f + 4 * std::sin (pi * (float) k / 3), -m - 1.8f + 4 * std::cos (pi * (float) k / 3), 3.6f, 3.6f); g.setColour (yellow); g.fillPath (p, t); }
        }
        for (int i = 0; i < 16; ++i)   // the field: leaves around a sixteen-pointed medallion
        {
            const auto t = turned (2 * pi * ((float) i + 0.5f) / 16);
            juce::Path leaf; leaf.startNewSubPath (0, -102); leaf.quadraticTo (7, -93, 0, -84); leaf.quadraticTo (-7, -93, 0, -102);
            g.setColour (i % 2 == 0 ? yellow : cream); g.fillPath (leaf, t);
        }
        juce::Path star; for (int i = 0; i < 32; ++i) { const float a = pi * (float) i / 16, r = i % 2 == 0 ? 84.0f : 71.0f; const juce::Point<float> p (c.x + r * std::sin (a), c.y - r * std::cos (a)); if (i == 0) star.startNewSubPath (p); else star.lineTo (p); }
        star.closeSubPath();
        g.setColour (dark); g.fillPath (star); g.setColour (yellow); g.strokePath (star, juce::PathStrokeType (1.6f));
        g.setColour (cream); g.drawEllipse (round (62), 1.6f);
        // the amp from above: its front, with the cloth and the knobs, towards the first spot
        {
            const auto box = juce::Rectangle<float> (92, 50).withCentre (c);
            g.setColour (ink.withAlpha (0.45f)); g.fillRoundedRectangle (box.translated (4, 5), 5);
            g.setColour (wood); g.fillRoundedRectangle (box, 5);
            g.setColour (ink.withAlpha (0.25f)); for (float x = box.getX() + 7; x < box.getRight() - 4; x += 6) g.drawLine (x, box.getY() + 2, x, box.getBottom() - 9, 0.8f);
            g.setColour (yellow); g.fillRect (box.withTop (box.getBottom() - 9).reduced (4, 1.5f));
            g.setColour (ink); g.drawRoundedRectangle (box, 5, 1.8f); g.drawLine (box.getX(), box.getBottom() - 9, box.getRight(), box.getBottom() - 9, 1.2f);
            juce::Path handle; handle.addRoundedRectangle (c.x - 15, c.y - 9, 30, 9, 4.0f); g.setColour (ink); g.fillPath (handle);
            g.setColour (cream); g.setFont (text (12.5f, true)); g.drawText ("FRONT", box.withTop (box.getBottom() - 25).withHeight (15), juce::Justification::centred);
        }
        for (int i = 0; i < ring::kSpots; ++i)
        {
            const auto how = spots[(size_t) i];
            const float a = pi + 2 * pi * (float) i / ring::kSpots, m = R + 25;   // the first at the bottom, then clockwise
            const auto t = turned (a);
            // the mic: its grille towards the amp
            juce::Path body, grille; body.addRoundedRectangle (-6.5f, -m - 12, 13, 25, 5.0f); grille.addRoundedRectangle (-6.5f, -m + 1, 13, 14, 6.0f);
            if (how == Spot::now) { g.setColour (yellow.withAlpha (0.55f)); g.fillEllipse (juce::Rectangle<float> (46, 46).withCentre (juce::Point<float> (0, -m).transformedBy (t))); }
            g.setColour (how == Spot::later ? sheet : how == Spot::now ? yellow : layers[(size_t) i]); g.fillPath (body, t);
            g.setColour (how == Spot::later ? paper : cream); g.fillPath (grille, t);
            g.setColour (how == Spot::later ? soft : ink);
            for (int k = 0; k < 3; ++k) { juce::Path l; l.startNewSubPath (-6, -m + 4.5f + 3.5f * (float) k); l.lineTo (6, -m + 4.5f + 3.5f * (float) k); g.strokePath (l, juce::PathStrokeType (0.8f), t); }
            g.strokePath (body, juce::PathStrokeType (1.5f), t); g.strokePath (grille, juce::PathStrokeType (1.5f), t);
            // its name, on the outside
            const float x = c.x + (m + 21) * std::sin (a), y = c.y - (m + 21) * std::cos (a);
            const int side = i == 0 || i == 4 ? 0 : i < 4 ? -1 : 1;
            g.setColour (how == Spot::later ? soft : ink); g.setFont (text (13.5f, how != Spot::later));
            const auto words = juce::String (i + 1) + "  " + ring::names[(size_t) i];
            if (side == 0) g.drawText (words, juce::Rectangle<float> (120, 17).withCentre ({ c.x, y + (i == 0 ? 6.0f : -6.0f) }), juce::Justification::centred);
            else
            {
                const juce::String name (ring::names[(size_t) i]); const bool two = name.containsChar (' ');
                auto b = juce::Rectangle<float> (60, 34).withCentre ({ x + (float) side * 30, y });
                const auto j = side < 0 ? juce::Justification::centredRight : juce::Justification::centredLeft;
                g.drawText (juce::String (i + 1) + "  " + name.upToFirstOccurrenceOf (" ", false, false), two ? b.removeFromTop (17) : b, j);
                if (two) g.drawText (name.fromFirstOccurrenceOf (" ", false, false), b, j);
            }
        }
    }

    struct Style final : juce::LookAndFeel_V4
    {
        Style()
        {
            setColour (juce::TextButton::buttonColourId, sheet);     setColour (juce::TextButton::buttonOnColourId, ink);
            setColour (juce::TextButton::textColourOffId, ink);      setColour (juce::TextButton::textColourOnId, sheet);
            setColour (juce::ComboBox::backgroundColourId, sheet);   setColour (juce::ComboBox::textColourId, ink);
            setColour (juce::ComboBox::outlineColourId, ink);        setColour (juce::ComboBox::arrowColourId, ink);
            setColour (juce::ComboBox::focusedOutlineColourId, green);
            setColour (juce::Label::textColourId, ink);              setColour (juce::Label::textWhenEditingColourId, ink);
            setColour (juce::Label::outlineWhenEditingColourId, juce::Colours::transparentBlack);
            setColour (juce::TextEditor::backgroundColourId, sheet); setColour (juce::TextEditor::textColourId, ink);
            setColour (juce::TextEditor::outlineColourId, ink);      setColour (juce::TextEditor::focusedOutlineColourId, green);
            setColour (juce::TextEditor::highlightColourId, yellow.withAlpha (0.55f)); setColour (juce::TextEditor::highlightedTextColourId, ink);
            setColour (juce::CaretComponent::caretColourId, ink);
            setColour (juce::Slider::textBoxTextColourId, ink);      setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            setColour (juce::ToggleButton::textColourId, ink);
            setColour (juce::PopupMenu::backgroundColourId, sheet);  setColour (juce::PopupMenu::textColourId, ink);
            setColour (juce::PopupMenu::headerTextColourId, soft);
            setColour (juce::PopupMenu::highlightedBackgroundColourId, green); setColour (juce::PopupMenu::highlightedTextColourId, sheet);
            setColour (juce::TooltipWindow::backgroundColourId, sheet); setColour (juce::TooltipWindow::textColourId, ink); setColour (juce::TooltipWindow::outlineColourId, ink);
        }
        juce::Font getTextButtonFont (juce::TextButton& b, int) override { return text (b.getProperties().contains ("main") ? 18.0f : b.getHeight() < 28 ? 13.0f : 14.5f, true); }
        juce::Font getComboBoxFont (juce::ComboBox& c) override { return text (c.getHeight() < 28 ? 13.5f : 14.5f); }
        juce::Font getPopupMenuFont() override { return text (15.0f); }
        juce::Font getLabelFont (juce::Label& l) override { return dynamic_cast<juce::Slider*> (l.getParentComponent()) != nullptr ? text (13.0f, true) : dynamic_cast<juce::ComboBox*> (l.getParentComponent()) != nullptr ? text (13.5f) : l.getFont(); }

        void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& c, bool over, bool down) override
        {
            auto r = b.getLocalBounds().toFloat().reduced (1.0f);
            const bool main = b.getProperties().contains ("main");
            const float alpha = b.isEnabled() ? 1.0f : 0.45f;
            if (main)   // a block of type, standing a little off the page
            {
                r = r.withTrimmedRight (3).withTrimmedBottom (3);
                g.setColour (ink.withMultipliedAlpha (alpha)); g.fillRoundedRectangle (r.translated (3, 3), 4.0f);
                if (down) r = r.translated (2, 2);
            }
            g.setColour ((down && ! main ? c.darker (0.12f) : over ? c.brighter (0.12f) : c).withMultipliedAlpha (alpha));
            g.fillRoundedRectangle (r, 4.0f);
            g.setColour (ink.withMultipliedAlpha (alpha)); g.drawRoundedRectangle (r, 4.0f, main ? 2.0f : 1.5f);
            if (b.hasKeyboardFocus (false)) { g.setColour (main ? ink : green); g.drawRoundedRectangle (r.reduced (3), 2.0f, 1.5f); }
        }
        void drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool) override
        {
            g.setFont (getTextButtonFont (b, b.getHeight()));
            g.setColour (b.findColour (b.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId).withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.5f));
            auto r = b.getLocalBounds().reduced (b.getProperties().contains ("left") ? 10 : 4, 0);
            if (b.getProperties().contains ("main")) r = r.withTrimmedRight (3).withTrimmedBottom (3);
            g.drawFittedText (b.getButtonText(), r, b.getProperties().contains ("left") ? juce::Justification::centredLeft : juce::Justification::centred, 1, 0.85f);
        }
        void drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& c) override
        {
            const float alpha = c.isEnabled() ? 1.0f : 0.45f;
            const auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h).reduced (1.0f);
            g.setColour (sheet.withMultipliedAlpha (alpha)); g.fillRoundedRectangle (r, 3.0f);
            g.setColour ((c.hasKeyboardFocus (true) ? green : ink).withMultipliedAlpha (alpha)); g.drawRoundedRectangle (r, 3.0f, c.hasKeyboardFocus (true) ? 2.2f : 1.4f);
            juce::Path p; const float x = (float) w - 14, y = (float) h / 2;
            p.addTriangle (x - 4.5f, y - 2.5f, x + 4.5f, y - 2.5f, x, y + 4.0f); g.fillPath (p);
        }
        void positionComboBoxText (juce::ComboBox& c, juce::Label& l) override
        {
            l.setBounds (4, 1, c.getWidth() - 26, c.getHeight() - 2);
            l.setFont (getComboBoxFont (c));
        }
        void drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float, juce::Slider::SliderStyle, juce::Slider& s) override
        {
            const float alpha = s.isEnabled() ? 1.0f : 0.4f, cy = (float) y + (float) h / 2, l = (float) x, r = (float) (x + w);
            const bool both = s.getMinimum() < 0 && s.getMaximum() > 0;
            const float zero = both ? l + (r - l) * (float) s.valueToProportionOfLength (0.0) : l;
            g.setColour (ink.withMultipliedAlpha (alpha)); g.fillRect (l, cy - 0.75f, r - l, 1.5f);
            if (both) g.fillRect (zero - 0.75f, cy - 5, 1.5f, 10.0f);
            g.fillRect (std::min (zero, pos), cy - 2, std::abs (pos - zero), 4.0f);
            const auto k = juce::Rectangle<float> (13, 13).withCentre ({ pos, cy });
            g.setColour (s.isEnabled() ? yellow : paper); g.fillEllipse (k);
            g.setColour (ink.withMultipliedAlpha (alpha)); g.drawEllipse (k, 1.8f);
            if (s.hasKeyboardFocus (true)) { g.setColour (green); g.drawEllipse (k.expanded (3), 1.5f); }
        }
        int getSliderThumbRadius (juce::Slider&) override { return 7; }
        void drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool) override
        {
            const auto box = juce::Rectangle<float> (16, 16).withCentre ({ 11, (float) b.getHeight() / 2 });
            const float alpha = b.isEnabled() ? 1.0f : 0.45f;
            g.setColour ((over ? sheet.brighter (0.2f) : sheet).withMultipliedAlpha (alpha)); g.fillRect (box);
            g.setColour ((b.hasKeyboardFocus (true) ? green : ink).withMultipliedAlpha (alpha)); g.drawRect (box, b.hasKeyboardFocus (true) ? 2.2f : 1.5f);
            if (b.getToggleState())
            {
                juce::Path t; t.startNewSubPath (box.getX() + 3, box.getCentreY()); t.lineTo (box.getX() + 7, box.getBottom() - 4); t.lineTo (box.getRight() - 2, box.getY() + 2);
                g.strokePath (t, juce::PathStrokeType (2.6f));
            }
            g.setFont (text (13.5f)); g.drawFittedText (b.getButtonText(), b.getLocalBounds().withTrimmedLeft (26), juce::Justification::centredLeft, 1);
        }
        juce::Rectangle<int> getTooltipBounds (const juce::String& t, juce::Point<int> p, juce::Rectangle<int> parent) override
        {
            const auto l = tip (t); const int w = (int) std::ceil (l.getWidth()) + 18, h = (int) std::ceil (l.getHeight()) + 12;
            return juce::Rectangle<int> (p.x > parent.getCentreX() ? p.x - w - 10 : p.x + 18, p.y > parent.getCentreY() ? p.y - h - 6 : p.y + 10, w, h).constrainedWithin (parent);
        }
        void drawTooltip (juce::Graphics& g, const juce::String& t, int w, int h) override
        {
            g.fillAll (sheet); g.setColour (ink); g.drawRect (0, 0, w, h, 1);
            tip (t).draw (g, juce::Rectangle<int> (w, h).toFloat().reduced (9, 6));
        }
        static juce::TextLayout tip (const juce::String& t)
        {
            juce::AttributedString a; a.append (t, text (13.5f), ink);
            juce::TextLayout l; l.createLayoutWithBalancedLineLengths (a, 300.0f);
            return l;
        }
    };

    // boxes and sliders take their colours when they are made, before they are on the panel
    inline void onPaper (juce::Slider& s)
    {
        s.setColour (juce::Slider::textBoxTextColourId, ink);
        for (int id : { juce::Slider::textBoxOutlineColourId, juce::Slider::textBoxBackgroundColourId }) s.setColour (id, juce::Colours::transparentBlack);
    }

    // ---- the X-ray plate ----
    class Plate final : public juce::Component
    {
    public:
        juce::TextButton before { "As recorded" }, after { "Lined up" }, listen { "Listen" }, trim { "Trim overlap" };

        Plate()
        {
            for (auto* b : { &before, &after }) { b->setClickingTogglesState (true); b->setRadioGroupId (3); b->setColour (juce::TextButton::buttonOnColourId, yellow); b->setColour (juce::TextButton::textColourOnId, ink); }
            after.setToggleState (true, juce::dontSendNotification);
            before.setTooltip ("How the mics heard it: each at its own distance and polarity");
            after.setTooltip ("Moved so that all of them hear it at the same moment, the same way up");
            trim.setClickingTogglesState (true); trim.setToggleState (true, juce::dontSendNotification);
            trim.setColour (juce::TextButton::buttonOnColourId, yellow); trim.setColour (juce::TextButton::textColourOnId, ink);
            trim.setTooltip ("Where the mics say the same thing they pile up. This finds those frequencies and brings them down in the blend. Switch it while you listen.");
            for (auto* b : { &before, &after, &listen, &trim }) addAndMakeVisible (*b);
        }

        bool lined() const { return after.getToggleState(); }
        bool trims() const { return trim.getToggleState(); }
        const XRay::Curve& trimmed() const { return cut; }   // in dB, as last shown

        void show (std::shared_ptr<const XRay> x, const std::vector<LayerSetting>& s, bool twoSides)
        {
            ray = std::move (x); set = s;
            curves.clear(); waves.clear();
            if (ray == nullptr || ray->size() == 0) { repaint(); return; }
            for (size_t i = 0; i < ray->size(); ++i) { curves.push_back (ray->curve (i, set[i])); waves.push_back (ray->blip (i, set[i], lined())); }
            on = 0;
            for (auto& q : set) on += q.on ? 1 : 0;
            sum = ray->together (set, true); raw = ray->together (set, false);
            full = sum;
            cut.fill (0.0f); if (trims()) cut = ray->pileUp (set, twoSides);
            for (size_t p = 0; p < sum.size(); ++p) sum[p] += cut[p];
            common = ray->shared (set); who = ray->leaders (set);
            top = -100;
            for (size_t i = 0; i < curves.size(); ++i) if (set[i].on) for (float v : curves[i]) top = std::max (top, v);
            if (on > 1) for (float v : full) top = std::max (top, v);
            top = std::ceil ((top + 2) / 6) * 6;
            repaint();
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (16, 14).removeFromTop (26);
            before.setBounds (r.removeFromLeft (88)); r.removeFromLeft (4);
            after.setBounds (r.removeFromLeft (68)); r.removeFromLeft (4);
            trim.setBounds (r.removeFromLeft (92)); r.removeFromLeft (4);
            listen.setBounds (r.removeFromLeft (58));
        }
        void mouseMove (const juce::MouseEvent& e) override { at = e.getPosition(); repaint(); }
        void mouseExit (const juce::MouseEvent&) override { at = { -1, -1 }; repaint(); }

        void paint (juce::Graphics& g) override
        {
            const auto all = getLocalBounds().toFloat();
            g.setColour (plate); g.fillRoundedRectangle (all, 6.0f);
            g.setColour (ink); g.drawRoundedRectangle (all.reduced (1.5f), 6.0f, 3.0f);
            g.setColour (haze.withAlpha (0.45f)); g.drawRoundedRectangle (all.reduced (6.0f), 3.0f, 1.0f);
            if (ray == nullptr || curves.empty()) return;
            auto r = getLocalBounds().reduced (16, 14);
            r.removeFromTop (34);
            timing (g, r.removeFromTop (118));
            r.removeFromTop (10);
            tone (g, r);
        }

    private:
        std::shared_ptr<const XRay> ray;
        std::vector<LayerSetting> set;
        std::vector<XRay::Curve> curves;
        std::vector<Mono> waves;
        XRay::Curve sum {}, raw {}, common {};
        std::array<int, XRay::kPoints> who {};
        XRay::Curve full {}, cut {};
        bool trimming() const { return lined() && on > 1 && *std::min_element (cut.begin(), cut.end()) < -0.5f; }
        int on = 0;
        float top = 0;
        juce::Point<int> at { -1, -1 };
        static constexpr float kSpan = 42.0f;   // dB from top to bottom
        static constexpr double kMs = 5.0;

        void label (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& s, bool strong = false, juce::Justification j = juce::Justification::centredLeft)
        { g.setColour (strong ? glow : haze); g.setFont (text (12.5f, strong)); g.drawText (s, r, j); }

        void timing (juce::Graphics& g, juce::Rectangle<int> r)
        {
            auto head = r.removeFromTop (18);
            label (g, head, "Timing", true); label (g, head, "one click, in milliseconds", false, juce::Justification::centredRight);
            auto feet = r.removeFromBottom (15);
            const auto f = r.toFloat();
            // from just before the first sound of any of them
            size_t first = (size_t) XRay::kBlipLength;
            for (size_t i = 0; i < waves.size(); ++i) if (set[i].on)
                for (size_t s = 0; s < waves[i].size(); ++s) if (std::abs (waves[i][s]) > 0.12f) { first = std::min (first, s); break; }
            const double from = (double) (first == (size_t) XRay::kBlipLength ? 0 : first) - 0.4e-3 * kRate, step = kMs * 1e-3 * kRate / f.getWidth();
            for (int ms = 0; ms <= (int) kMs; ++ms)
            {
                const float x = f.getX() + f.getWidth() * (float) ((ms + 0.4) / kMs);
                if (x > f.getRight()) break;
                g.setColour (haze.withAlpha (0.18f)); g.fillRect (x, f.getY(), 1.0f, f.getHeight());
                label (g, juce::Rectangle<int> ((int) x - 20, feet.getY(), 40, 15), juce::String (ms), false, juce::Justification::centred);
            }
            g.setColour (haze.withAlpha (0.3f)); g.fillRect (f.getX(), f.getCentreY(), f.getWidth(), 1.0f);
            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (r);
            for (size_t i = waves.size(); i-- > 0;)
            {
                if (! set[i].on) continue;
                juce::Path p;
                for (float x = 0; x <= f.getWidth(); x += 1.0f)
                {
                    const double s = from + x * step; const long k = (long) std::floor (s);
                    auto v = [&] (long n) { return n >= 0 && n < (long) waves[i].size() ? waves[i][(size_t) n] : 0.0f; };
                    const float y = f.getCentreY() - 0.46f * f.getHeight() * (v (k) + (float) (s - (double) k) * (v (k + 1) - v (k)));
                    if (x == 0) p.startNewSubPath (f.getX(), y); else p.lineTo (f.getX() + x, y);
                }
                g.setColour (layers[i]); g.strokePath (p, juce::PathStrokeType (2.0f));
            }
        }

        void tone (juce::Graphics& g, juce::Rectangle<int> r)
        {
            auto head = r.removeFromTop (18);
            label (g, head, "Tone", true);
            // what the lines mean, from the right
            auto key = [&] (const juce::String& s, int w, auto&& draw) { auto b = head.removeFromRight (w); label (g, b.withTrimmedLeft (24), s); draw (b.removeFromLeft (18).toFloat().withSizeKeepingCentre (18, 8)); };
            if (on > 1)
            {
                key ("Shared", 66, [&] (juce::Rectangle<float> b) { hatch (g, b, [&] { juce::Path p; p.addRectangle (b); return p; }()); });
                key ("Before", 72, [&] (juce::Rectangle<float> b) { const float d[] = { 4, 3 }; g.setColour (glow.withAlpha (0.8f)); g.drawDashedLine ({ b.getX(), b.getCentreY(), b.getRight(), b.getCentreY() }, d, 2, 1.4f); });
                if (trimming()) key ("Trimmed", 80, [&] (juce::Rectangle<float> b) { g.setColour (yellow.withAlpha (0.55f)); g.fillRect (b); });
                key ("Together", 84, [&] (juce::Rectangle<float> b) { g.setColour (glow); g.fillRect (b.withSizeKeepingCentre (18, 3)); });
            }
            auto feet = r.removeFromBottom (16);
            auto strip = r.removeFromBottom (on > 1 ? 24 : 2); strip.removeFromTop (6);
            const auto f = r.toFloat();
            auto X = [&] (int p) { return f.getX() + f.getWidth() * (float) p / (XRay::kPoints - 1); };
            auto xOf = [&] (double hz) { return f.getX() + f.getWidth() * (float) (std::log (hz / XRay::kLow) / std::log (XRay::kHigh / XRay::kLow)); };
            auto Y = [&] (float dB) { return f.getY() + f.getHeight() * juce::jlimit (0.0f, 1.0f, (top - dB) / kSpan); };
            for (double hz : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
            {
                g.setColour (haze.withAlpha (0.18f)); g.fillRect (xOf (hz), f.getY(), 1.0f, f.getHeight());
                label (g, juce::Rectangle<int> ((int) xOf (hz) - 25, feet.getY(), 50, 16), hz >= 1000 ? juce::String (hz / 1000) + "k" : juce::String (hz), false, juce::Justification::centred);
            }
            for (float dB = top - 12; dB > top - kSpan; dB -= 12) { g.setColour (haze.withAlpha (0.18f)); g.fillRect (f.getX(), Y (dB), f.getWidth(), 1.0f); }

            auto line = [&] (const XRay::Curve& c) { juce::Path p; for (int i = 0; i < XRay::kPoints; ++i) { if (i == 0) p.startNewSubPath (X (i), Y (c[0])); else p.lineTo (X (i), Y (c[(size_t) i])); } return p; };
            if (on > 1)
            {
                auto under = line (common); under.lineTo (f.getRight(), f.getBottom()); under.lineTo (f.getX(), f.getBottom()); under.closeSubPath();
                hatch (g, f, under);
                for (size_t i = 0; i < curves.size(); ++i)   // what it has over and above that
                {
                    if (! set[i].on) continue;
                    auto p = line (curves[i]);
                    for (int k = XRay::kPoints - 1; k >= 0; --k) p.lineTo (X (k), Y (common[(size_t) k]));
                    p.closeSubPath();
                    g.setColour (layers[i].withAlpha (0.20f)); g.fillPath (p);
                }
            }
            for (size_t i = curves.size(); i-- > 0;) if (set[i].on) { g.setColour (layers[i]); g.strokePath (line (curves[i]), juce::PathStrokeType (2.0f)); }
            if (on > 1)
            {
                const float dash[] = { 5, 4 }; juce::Path d;
                juce::PathStrokeType (1.4f).createDashedStroke (d, line (raw), dash, 2);
                g.setColour (glow.withAlpha (0.75f)); g.fillPath (d);
                if (trimming())   // what was taken out of the sum
                {
                    auto p = line (full);
                    for (int k = XRay::kPoints - 1; k >= 0; --k) p.lineTo (X (k), Y (sum[(size_t) k]));
                    p.closeSubPath();
                    g.setColour (yellow.withAlpha (0.55f)); g.fillPath (p);
                }
                g.setColour (glow); g.strokePath (line (lined() ? sum : raw), juce::PathStrokeType (2.6f));

                // who is the strongest where
                const auto s = strip.toFloat();
                g.setColour (haze.withAlpha (0.16f)); g.fillRect (s);
                for (int a = 0; a < XRay::kPoints;)
                {
                    int b = a; while (b < XRay::kPoints && who[(size_t) b] == who[(size_t) a]) ++b;
                    if (const int w = who[(size_t) a]; w >= 0)
                    {
                        const auto seg = juce::Rectangle<float> (X (a), s.getY(), X (std::min (b, XRay::kPoints - 1)) - X (a) - 1.5f, s.getHeight());
                        if (seg.getWidth() > 0) { g.setColour (layers[(size_t) w]); g.fillRect (seg); }
                        if (seg.getWidth() > 20)
                        {
                            const auto name = ray->all()[(size_t) w]->name;
                            g.setColour (plate); g.setFont (text (12.5f, true));
                            const bool fits = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), name) < seg.getWidth() - 8;
                            g.drawText (fits ? name : juce::String (w + 1), seg, juce::Justification::centred);
                        }
                    }
                    a = b;
                }
            }
            if (r.contains (at)) hover (g, f, X, Y);
        }

        template <typename FX, typename FY> void hover (juce::Graphics& g, juce::Rectangle<float> f, FX&& X, FY&& Y)
        {
            const int p = juce::jlimit (0, XRay::kPoints - 1, juce::roundToInt (((float) at.x - f.getX()) / f.getWidth() * (XRay::kPoints - 1)));
            const double hz = XRay::hz (p);
            g.setColour (glow.withAlpha (0.5f)); g.fillRect (X (p), f.getY(), 1.0f, f.getHeight());
            struct Row { juce::String name; float dB; juce::Colour c; };
            std::vector<Row> rows;
            for (size_t i = 0; i < curves.size(); ++i) if (set[i].on) rows.push_back ({ ray->all()[i]->name, curves[i][(size_t) p], layers[i] });
            if (on > 1) rows.push_back ({ "Together", (lined() ? sum : raw)[(size_t) p], glow });
            for (auto& q : rows) { const auto c = juce::Point<float> (X (p), Y (q.dB)); g.setColour (plate); g.fillEllipse (juce::Rectangle<float> (11, 11).withCentre (c)); g.setColour (q.c); g.fillEllipse (juce::Rectangle<float> (7, 7).withCentre (c)); }
            auto b = juce::Rectangle<float> (164, 24.0f + 16.0f * (float) rows.size()).withPosition (X (p) + (X (p) > f.getCentreX() ? -174.0f : 10.0f), f.getY() + 4);
            g.setColour (sheet); g.fillRoundedRectangle (b, 3); g.setColour (ink); g.drawRoundedRectangle (b, 3, 1.2f);
            b.reduce (8, 4);
            g.setFont (text (12.5f, true)); g.drawText (hz >= 1000 ? juce::String (hz / 1000, 1) + " kHz" : juce::String (juce::roundToInt (hz)) + " Hz", b.removeFromTop (16), juce::Justification::centredLeft);
            for (auto& q : rows)
            {
                auto l = b.removeFromTop (16);
                g.setColour (q.c == glow ? ink : q.c); g.fillRect (l.removeFromLeft (14).withSizeKeepingCentre (10, 4).translated (-2, 0));
                g.setColour (ink); g.setFont (text (12.5f)); g.drawText (juce::String (q.dB, 1) + " dB", l.removeFromRight (56), juce::Justification::centredRight); g.drawText (q.name, l, juce::Justification::centredLeft, true);
            }
        }

        static void hatch (juce::Graphics& g, juce::Rectangle<float> r, const juce::Path& shape)
        {
            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (shape);
            g.setColour (glow.withAlpha (0.10f)); g.fillRect (r);
            g.setColour (glow.withAlpha (0.20f));
            for (float x = r.getX() - r.getHeight(); x < r.getRight(); x += 6) g.drawLine (x, r.getBottom(), x + r.getHeight(), r.getY(), 1.0f);
        }
    };

    // ---- one layer's controls beside the plate ----
    class LayerRow final : public juce::Component
    {
    public:
        std::function<void()> changed;
        LayerRow()
        {
            onB.setClickingTogglesState (true);
            level.setRange (-24, 12, 0.5); level.setTextValueSuffix (" dB"); level.setTooltip ("How loud it is in the mix. At 0 they are all matched.");
            nudge.setRange (-2.0, 2.0, 1000.0 / kRate); nudge.setNumDecimalPlacesToDisplay (2); nudge.setTextValueSuffix (" ms"); nudge.setTooltip ("Moves it by hand, a sample at a time, from where it was lined up. Right is later.");
            for (auto* s : { &level, &nudge })
            {
                onPaper (*s);
                s->setSliderStyle (juce::Slider::LinearHorizontal);
                s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 58, 20);
                s->setDoubleClickReturnValue (true, 0.0);
                s->onValueChange = [this] { tell(); };
                addAndMakeVisible (*s);
            }
            flip.setClickingTogglesState (true);
            flip.setTooltip ("Turns it upside down (reverses its polarity), on top of what was found");
            flip.onClick = [this] { tell(); };
            onB.setTooltip ("In the mix, or out of it");
            onB.onClick = [this] { tell(); };
            addAndMakeVisible (flip); addAndMakeVisible (onB);
        }
        void show (size_t i, const juce::String& n, const juce::String& w, const LayerSetting& s)
        {
            index = i; name = n; where = w; now = s;
            for (auto* c : std::initializer_list<juce::Component*> { &level, &nudge, &flip }) c->setEnabled (true);   // a disabled button doesn't take a new state
            onB.setToggleState (s.on, juce::dontSendNotification); flip.setToggleState (s.flip, juce::dontSendNotification);
            onB.setButtonText (s.on ? "On" : "Off");
            level.setValue (s.levelDb, juce::dontSendNotification); nudge.setValue (s.nudge * 1000.0 / kRate, juce::dontSendNotification);
            level.setEnabled (s.on); nudge.setEnabled (s.on); flip.setEnabled (s.on);
            repaint();
        }
        LayerSetting setting() const { return now; }
        // half the height, for a full plate: the level and no more
        void setCompact (bool c) { if (c != compact) { compact = c; nudge.setVisible (! c); resized(); repaint(); } }
        void resized() override
        {
            auto r = getLocalBounds(); r.removeFromTop (compact ? 1 : 3);
            auto a = r.removeFromTop (20); onB.setBounds (a.removeFromRight (40));
            r.removeFromTop (compact ? 0 : 2);
            auto b = r.removeFromTop (21); flip.setBounds (b.removeFromRight (40)); level.setBounds (b.withTrimmedLeft (46).withTrimmedRight (4));
            r.removeFromTop (1);
            nudge.setBounds (r.removeFromTop (21).withTrimmedLeft (46).withTrimmedRight (44));
        }
        void paint (juce::Graphics& g) override
        {
            g.setColour (rule); g.fillRect (0, 0, getWidth(), 1);
            const int up = compact ? 2 : 0;
            disc (g, { 0, 3.5f - (float) up, 19, 19 }, index, now.on);
            g.setColour (now.on ? ink : soft); g.setFont (text (14.5f, true));
            const int w = std::min (getWidth() - 72, (int) std::ceil (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), name)) + 8);
            g.drawText (name, 25, 3 - up, w, 20, juce::Justification::centredLeft, true);
            g.setColour (soft); g.setFont (text (12.5f)); g.drawText (where, 25 + w, 3 - up, getWidth() - 25 - w - 46, 20, juce::Justification::centredLeft, true);
            g.drawText ("Level", 0, compact ? 21 : 25, 46, 21, juce::Justification::centredLeft);
            if (! compact) g.drawText ("Nudge", 0, 47, 46, 21, juce::Justification::centredLeft);
        }
    private:
        size_t index = 0;
        bool compact = false;
        juce::String name, where;
        LayerSetting now;
        juce::Slider level, nudge;
        juce::TextButton flip { "Flip" }, onB { "On" };
        void tell()
        {
            now.on = onB.getToggleState(); now.flip = flip.getToggleState(); now.nudge = nudge.getValue() * kRate / 1000.0; now.levelDb = (float) level.getValue();
            if (changed) changed();
        }
    };
}
