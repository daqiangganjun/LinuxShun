#pragma once
#include <windows.h>
#include <QFontDatabase>
#include <QPainter>
#include <QPainterPath>
#include <QTextLayout>
#include <QPicture>
#include <QGuiApplication>
#include <QScreen>
#include <QTimer>
#include <QVariantAnimation>
#include <QPointer>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

using INT=int;
using WORD=uint16_t;
constexpr int PixelFormat32bppPARGB=QImage::Format_ARGB32_Premultiplied;
namespace Gdiplus {
using REAL=float;
using PointF=QPointF;
using SmoothingMode=bool;
constexpr bool SmoothingModeNone=false,SmoothingModeAntiAlias=true;
constexpr int PixelOffsetModeHalf=0,TextRenderingHintAntiAliasGridFit=0,FontStyleRegular=0,FontStyleBold=1,
 UnitPixel=1,LineJoinRound=1,LineCapRound=1,StringAlignmentCenter=1,StringFormatFlagsNoWrap=1,
 StringFormatFlagsMeasureTrailingSpaces=2,StringFormatFlagsLineLimit=4,StringTrimmingEllipsisCharacter=1,StringTrimmingNone=0;
struct RectF {
    float X=0,Y=0,Width=0,Height=0;
    operator QRectF() const {return {X,Y,Width,Height};}
    void Inflate(float dx,float dy){X-=dx;Y-=dy;Width+=2*dx;Height+=2*dy;}
    void Offset(float x,float y){X+=x;Y+=y;}
};
struct Color : QColor {
    Color(int a,int r,int g,int b):QColor(r,g,b,a){}
};
using Brush=QBrush;
using SolidBrush=QBrush;
struct Pen: QPen {
    Pen(QColor c,float w):QPen(QBrush(c),w){}
    void SetLineJoin(int){setJoinStyle(Qt::RoundJoin);}
    void SetStartCap(int){setCapStyle(Qt::RoundCap);}
    void SetEndCap(int){setCapStyle(Qt::RoundCap);}
};
struct FontFamily {
    QString family;
    explicit FontFamily(const wchar_t* name):family(QString::fromWCharArray(name)){}
    bool IsStyleAvailable(int) const {return IsAvailable();}
    bool IsAvailable() const {return QFontDatabase::hasFamily(family);}
    static const FontFamily* GenericSansSerif(){static const FontFamily f(L"sans-serif");return &f;}
};
struct Font: QFont {
    Font(const FontFamily* f,float size,int style,int): QFont(QGuiApplication::font())
    {
        if (f->IsAvailable()) setFamily(f->family);
        setPixelSize(int(size));
        setBold(style==FontStyleBold);
    }
};
struct StringFormat {
    int flags=0;
    bool center=false,middle=false,elide=false;
    static StringFormat GenericTypographic(){return {};}
    int GetFormatFlags()const{return flags;}
    void SetFormatFlags(int f){flags=f;}
    void SetAlignment(int c){center=c;}
    void SetLineAlignment(int c){middle=c;}
    void SetTrimming(int t){elide=t;}
};
struct GraphicsPath: QPainterPath {
    void AddRectangle(RectF r){addRect(r);}
    void AddArc(float x,float y,float w,float h,float a,float span){
        if (isEmpty()) arcMoveTo({x,y,w,h},-a);
        arcTo({x,y,w,h},-a,-span);
    }
    void CloseFigure(){closeSubpath();}
};
struct Bitmap: QImage {
    Bitmap(int w,int h,int):QImage(w,h,QImage::Format_ARGB32_Premultiplied){}
    Bitmap(int w,int h,int stride,int,BYTE* data):QImage(data,w,h,stride,QImage::Format_ARGB32_Premultiplied){}
};
class Graphics {
public:
    QPainter p;
    explicit Graphics(QPaintDevice* device):p(device){p.setRenderHint(QPainter::Antialiasing);}
    void Clear(const QColor& c){
        if (p.device()->devType()==QInternal::Picture) return;
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillRect(p.viewport(),c);
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    }
    void SetSmoothingMode(bool on){p.setRenderHint(QPainter::Antialiasing,on);}
    bool GetSmoothingMode()const{return p.testRenderHint(QPainter::Antialiasing);}
    void SetPixelOffsetMode(int){p.setRenderHint(QPainter::SmoothPixmapTransform);}
    void SetTextRenderingHint(int){p.setRenderHint(QPainter::TextAntialiasing);}
    void DrawLines(const Pen* pen,const PointF* lines,int n){p.setPen(*pen);p.drawPolyline(lines,n);}
    void FillPath(const Brush* b,const GraphicsPath* path){p.fillPath(*path,*b);}
    void DrawPath(const Pen* pen,const GraphicsPath* path){p.strokePath(*path,*pen);}
    void FillRectangle(const Brush* b,RectF r){p.fillRect(QRectF(r),*b);}
    void FillRectangle(const Brush* b,int x,int y,int w,int h){p.fillRect(x,y,w,h,*b);}
    void DrawEllipse(const Pen* pen,RectF r){p.setPen(*pen);p.setBrush(Qt::NoBrush);p.drawEllipse(QRectF(r));}
    void DrawArc(const Pen* pen,RectF r,float from,float sweep){p.setPen(*pen);p.drawArc(QRectF(r),qRound(-16*from),qRound(-16*sweep));}
    void FillEllipse(const Brush* b,RectF r){p.setPen(Qt::NoPen);p.setBrush(*b);p.drawEllipse(QRectF(r));}
    void MeasureString(const wchar_t* text,int n,const Font* f,const PointF&,const StringFormat* fmt,RectF* box)
    {
        MeasureString(text,n,f,{0,0,100000,100000},fmt,box);
    }
    void MeasureString(const wchar_t* text,int n,const Font* f,RectF area,const StringFormat* fmt,RectF* box,int* fitted=nullptr,int* lines=nullptr)
    {
        QString s=QString::fromWCharArray(text,n);
        QFontMetricsF m(*f);
        *box={0,0,float(m.horizontalAdvance(s)),float(m.height())};
        if (lines) *lines=1;
        if (fitted) *fitted=n;
        if (box->Width<=area.Width || (fmt->flags&StringFormatFlagsNoWrap)) return;
        QTextLayout layout(s,*f);
        QTextOption options;
        options.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        layout.setTextOption(options);
        layout.beginLayout();
        int used=0,count=0;
        float width=0,height=0;
        for (;;) {
            auto line=layout.createLine();
            if (!line.isValid()) break;
            line.setLineWidth(area.Width);
            if (count && height+line.height()>area.Height) break;
            height+=line.height();
            width=std::max(width,float(line.naturalTextWidth()));
            used+=line.textLength();
            ++count;
        }
        layout.endLayout();
        if (lines) *lines=count;
        if (fitted) *fitted=int(s.left(used).toStdWString().size());
        *box={0,0,width,height};
    }
    void DrawString(const wchar_t* text,int n,const QFont* f,RectF r,const StringFormat* fmt,const Brush* color)
    {
        auto s=QString::fromWCharArray(text,n);
        p.setFont(*f);
        p.setPen(color->color());
        if (fmt->elide) s=QFontMetricsF(*f).elidedText(s,Qt::ElideRight,r.Width);
        int flags=(fmt->center?Qt::AlignHCenter:Qt::AlignLeft)|(fmt->middle?Qt::AlignVCenter:Qt::AlignTop);
        if (!(fmt->flags&StringFormatFlagsNoWrap) && !fmt->center) flags|=Qt::TextWordWrap;
        // 中文走后备字体时比主字体的行高高，按行高裁剪会切掉下沿。
        if (fmt->flags&StringFormatFlagsNoWrap) flags|=Qt::TextDontClip;
        p.drawText(QRectF(r),flags,s);
    }
};
}

struct MONITORINFO {unsigned size; RECT rcMonitor,rcWork;};
constexpr int MONITOR_DEFAULTTONEAREST=1,MONITOR_DEFAULTTONULL=0,SW_HIDE=0;
using LONGLONG=int64_t;
constexpr UINT WM_KEYCONFLICT=99,WM_TIMER=100,WM_HOTKEY=101, WM_MOUSEMOVE=102,WM_LBUTTONDOWN=103,WM_LBUTTONUP=104,WM_RBUTTONDOWN=105,
 WM_RBUTTONUP=106,WM_MBUTTONDOWN=107,WM_MBUTTONUP=108,WM_XBUTTONDOWN=109,WM_XBUTTONUP=110,WM_MOUSEWHEEL=111,WM_MOUSEHWHEEL=112;
HMONITOR MonitorFromPoint(POINT p,int mode);
bool GetMonitorInfoW(HMONITOR m,MONITORINFO* info);
inline void InflateRect(RECT* r,int x,int y){r->left-=x;r->top-=y;r->right+=x;r->bottom+=y;}
inline void OffsetRect(RECT* r,int x,int y){r->left+=x;r->top+=y;r->right+=x;r->bottom+=y;}
inline void UnionRect(RECT* dst,RECT* a,RECT* b){
    *dst={std::min(a->left,b->left),std::min(a->top,b->top),std::max(a->right,b->right),std::max(a->bottom,b->bottom)};
}
inline bool PtInRect(const RECT* r,POINT p){return p.x>=r->left && p.x<r->right && p.y>=r->top && p.y<r->bottom;}

// 等已经收起的轨迹、提示和卡片从合成画面中消失，再执行 job。
void whenOverlaysGone(std::function<void()> job);
// 退出时关闭确认：在等的和之后收起的窗口都立即销毁，否则会收到指向已销毁输出的事件。
void confirmOverlays(bool on);
class Layer;
struct HWND__: QObject {
    using Callback=std::function<void(UINT,WPARAM,LPARAM)>;
    explicit HWND__(Callback handler={},bool interactive=false);
    ~HWND__();
    Callback handler;
    bool interactive;
    bool framed=false, rounded=true; // 卡片：圆角、细边、阴影
    POINT origin{};
    QSize size;
    QMap<UINT_PTR,QTimer*> timers;
    std::vector<std::unique_ptr<Layer>> layers;
    QString shortcutGroup=QStringLiteral("rule");
    std::function<void(POINT)> pressed;
    std::function<void(POINT)> clicked;
    std::function<void(POINT)> hovered;
    void present(const QPicture& picture,QSize size,POINT at);
    void present(const QImage& image,POINT at,int alpha=255);
    void hide();
    // 淡入淡出（约 150 毫秒），中途改向时从当前透明度接着走。
    void fade(const QImage& image,POINT at,int alpha);
    void fadeOut();
    void finishFade();
    void ramp(int target,int ms);
    std::unique_ptr<QVariantAnimation> fading;
    QImage faded;
    int opacity=0;
};
inline bool GetWindowRect(HWND window,RECT* out){
    *out={window->origin.x,window->origin.y,window->origin.x+window->size.width(),window->origin.y+window->size.height()};
    return true;
}
inline void ShowWindow(HWND window,int){window->hide();}
UINT_PTR SetTimer(HWND window,UINT_PTR id,UINT ms,void*);
void KillTimer(HWND window,UINT_PTR id);
bool RegisterHotKey(HWND window,int id,UINT mods,UINT key);
void UnregisterHotKey(HWND window,int id);
bool PostMessageW(HWND window,UINT message,WPARAM w,LPARAM l);
