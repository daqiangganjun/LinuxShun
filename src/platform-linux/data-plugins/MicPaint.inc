    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    auto color=[](uint32_t value,float alpha=1.f){
        auto result=QColor::fromRgba(value);
        result.setAlphaF(result.alphaF()*alpha);
        return result;
    };
    const auto radius=look.rounded ? (p.height-1)*.5 : 0.;
    painter.setPen(color(edge));
    painter.setBrush(color(bg));
    painter.drawRoundedRect(QRectF(.5,.5,p.width-1,p.height-1),radius,radius);
    float x=p.padX;
    const float mid=p.height*.5f;
    const auto active=p.problem ? danger : snap.speaking ? accent:sub;
    painter.setPen(Qt::NoPen);
    if (p.showConsumerSlot) {
        QRectF area(x,mid-p.iconSize/2,p.iconSize,p.iconSize);
        QIcon icon;
        if (!consumers.apps.empty()) {
            auto name=QString::fromStdWString(consumers.apps.front().aumid);
            if (!name.contains(u'/')) icon=QIcon::fromTheme(name);
        }
        if (!icon.isNull()) icon.paint(&painter,area.toRect());
        else {
            painter.setBrush(color(sub,.25));
            painter.drawEllipse(area);
            painter.setPen(color(ink));
            painter.drawText(area,Qt::AlignCenter,QStringLiteral("?"));
        }
        if (consumers.totalCount>1) {
            QRectF badge(area.right()-px(7),mid,px(11),px(11));
            painter.setPen(Qt::NoPen);
            painter.setBrush(color(accentFill));
            painter.drawEllipse(badge);
            painter.setPen(Qt::white);
            QFont small;small.setPixelSize(px(9));
            painter.setFont(small);
            painter.drawText(badge,Qt::AlignCenter,QString::number(consumers.totalCount));
        }
    } else {
        const float r=p.dotDiam/2;
        QPointF pos(x+r,mid);
        if (snap.speaking && !p.problem) {
            const float halo=r+std::max(2.f,px(3)*(.45f+.55f*snap.level));
            painter.setBrush(color(accent,.24));
            painter.drawEllipse(pos,halo,halo);
        }
        painter.setBrush(color(active));
        painter.drawEllipse(pos,r,r);
    }
    x+=p.indicatorW+p.dotGap;
    if (p.drawLabel && p.layout) {
        painter.setFont(p.font);
        painter.setPen(color(p.problem?danger:snap.speaking?ink:sub));
        painter.drawText(QRectF(x,0,p.labelWidth,p.height),Qt::AlignVCenter,QString::fromStdWString(p.labelText));
        x+=p.labelWidth+p.labelGap;
    }
    const float minH=std::max(2.f,px(kBarMinHeight)),maxH=std::max(minH+2,px(kBarMaxHeight));
    QPolygonF top,bottom;
    painter.setPen(Qt::NoPen);
    for (size_t i=0;i<kBarCount;i++) {
        const float v=p.problem?0:std::clamp(snap.bars[i],0.f,1.f);
        const auto h=std::round(minH+(maxH-minH)*v);
        if (cfg.visualStyle==VisualStyle::Wave) {
            const auto center=x+p.waveWidth*i/(kBarCount-1);
            top<<QPointF(center,mid-h*.5);
            bottom.prepend(QPointF(center,mid+h*.5));
        } else {
            const float r=look.rounded ? p.barW*.5f:0;
            painter.setBrush(color(active,.45f+.55f*v));
            painter.drawRoundedRect(QRectF(x+i*(p.barW+p.barGap),std::round(mid-h*.5f),p.barW,h),r,r);
        }
    }
    if (!top.empty()) {
        painter.setBrush(color(active,.3f));
        painter.drawPolygon(top+bottom);
        painter.setPen(QPen(color(active),std::max(1.25f,px(1.4f))));
        painter.drawPolyline(top);
        painter.drawPolyline(bottom);
    }
    return true;
}
