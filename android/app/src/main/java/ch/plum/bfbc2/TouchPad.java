package ch.plum.bfbc2;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.view.HapticFeedbackConstants;
import android.view.MotionEvent;
import android.view.View;

/**
 * On-screen FPS gamepad overlay for Call of Duty: Modern Warfare 3 with smart menu tap-through
 * and high-contrast outlined labels readable on both bright and dark scenes.
 */
public class TouchPad extends View {
    public interface Listener {
        void onPad(int buttons, int lt, int rt, int lx, int ly, int rx, int ry);
        void onTap(float nx, float ny);
        default void onExit() {}
    }

    static final int DUP = 0x0001, DDOWN = 0x0002, DLEFT = 0x0004, DRIGHT = 0x0008,
            START = 0x0010, BACK = 0x0020, L3 = 0x0040, R3 = 0x0080,
            LB = 0x0100, RB = 0x0200, A = 0x1000, B = 0x2000, X = 0x4000, Y = 0x8000;
    static final int LT = -1, RT = -2;

    static final class Btn {
        String label; final int bit; final boolean right; final float fx, fy, fr; final int color;
        float cx, cy, r; int pointer = -1;
        Btn(String label, int bit, boolean right, float fx, float fy, float fr, int color) {
            this.label = label; this.bit = bit; this.right = right; this.fx = fx; this.fy = fy; this.fr = fr; this.color = color;
        }
    }

    private static final int GREEN = Color.rgb(96, 186, 70), RED = Color.rgb(225, 62, 50),
            BLUE = Color.rgb(78, 185, 225), GOLD = Color.rgb(245, 183, 49),
            AMBER = Color.rgb(235, 148, 42), GREY = Color.rgb(212, 216, 224);

    private final Btn[] btns = {
            new Btn("A", A, true, 0.30f, 0.82f, 0.070f, GREEN),
            new Btn("B", B, true, 0.14f, 0.68f, 0.070f, RED),
            new Btn("X", X, true, 0.45f, 0.68f, 0.070f, BLUE),
            new Btn("Y", Y, true, 0.30f, 0.54f, 0.070f, GOLD),
            new Btn(S.t(R.string.touch_fire), RT, true, 0.14f, 0.34f, 0.088f, AMBER),
            new Btn(S.t(R.string.touch_aim), LT, true, 0.36f, 0.30f, 0.072f, BLUE),
            new Btn("RB", RB, true, 0.14f, 0.13f, 0.052f, GREY),
            new Btn("LB", LB, true, 0.36f, 0.11f, 0.052f, GREY),
            new Btn("☰", START, true, 0.62f, 0.08f, 0.046f, GREY),
            new Btn("◫", BACK, false, 0.62f, 0.08f, 0.046f, GREY),
            new Btn("L3", L3, false, 0.14f, 0.48f, 0.050f, GREY),
            new Btn("▲", DUP, false, 0.22f, 0.12f, 0.048f, GREY),
            new Btn("▼", DDOWN, false, 0.22f, 0.32f, 0.048f, GREY),
            new Btn("◀", DLEFT, false, 0.11f, 0.22f, 0.048f, GREY),
            new Btn("▶", DRIGHT, false, 0.33f, 0.22f, 0.048f, GREY),
    };

    void refreshLabels() {
        for (Btn b : btns) {
            if (b.bit == RT) b.label = S.t(R.string.touch_fire);
            else if (b.bit == LT) b.label = S.t(R.string.touch_aim);
        }
        invalidate();
    }

    private final Listener listener;
    private final SharedPreferences prefs; private boolean invert,aimFire,vibrate,edit; private float btnSize,btnAlpha,deadzone; private int page=0; private Btn dragBtn; private int dragId=-1;
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG), ring = new Paint(Paint.ANTI_ALIAS_FLAG), text = new Paint(Paint.ANTI_ALIAS_FLAG);

    private int stickPointer = -1, camPointer = -1, pendingPointer = -1, fireAimPointer = -1;
    private float pendingX0, pendingY0, fireAimX, fireAimY, stickX0, stickY0, stickX, stickY, camX, camY, camDx, camDy;
    private long pendingDownAt, fireAimLast, camLast;
    private int lastButtons, lastLt, lastRt, lastLx, lastLy, lastRx, lastRy;

    public TouchPad(Context c, Listener l) {
        super(c);
        listener = l;
        prefs=c.getSharedPreferences("launcher",Context.MODE_PRIVATE);
        invert="1".equals(Launcher.get(prefs,"invert_look")); aimFire="1".equals(Launcher.get(prefs,"aim_fire"));
        vibrate="1".equals(Launcher.get(prefs,"vibrate")); edit="1".equals(Launcher.get(prefs,"edit_layout"));
        btnSize=Float.parseFloat(Launcher.get(prefs,"btn_size")); btnAlpha=Float.parseFloat(Launcher.get(prefs,"btn_alpha"));
        deadzone=Float.parseFloat(Launcher.get(prefs,"deadzone"));
        ring.setStyle(Paint.Style.STROKE);
        text.setTextAlign(Paint.Align.CENTER);
        text.setTypeface(Typeface.create(Typeface.DEFAULT_BOLD, Typeface.BOLD));
        text.setShadowLayer(4f, 0f, 1.5f, Color.argb(210, 0, 0, 0));
        setHapticFeedbackEnabled(true);
    }

    private float stickRadius() { return getHeight() * 0.13f; }
    private float tapSlop() { return Math.max(14f, getHeight() * 0.018f); }
    private boolean inStickZone(float x, float y) { return x < getWidth() * 0.42f && y > getHeight() * 0.42f; }

    @Override protected void onSizeChanged(int w, int h, int ow, int oh) {
        for (Btn b : btns) { b.r=b.fr*h*btnSize; b.cx=b.right?w-b.fx*h:b.fx*h; b.cy=b.fy*h; float px=prefs.getFloat("btn_"+b.bit+"_x",-1),py=prefs.getFloat("btn_"+b.bit+"_y",-1); if(px>=0){b.cx=px*w;b.cy=py*h;} }
        ring.setStrokeWidth(Math.max(2f, h * 0.004f));
    }

    private Btn hit(float x, float y) {
        for (Btn b : btns) {
            float dx = x - b.cx, dy = y - b.cy, rr = b.r * 1.45f;
            if (dx * dx + dy * dy <= rr * rr) return b;
        }
        return null;
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        int act = e.getActionMasked(), idx = e.getActionIndex(), id = e.getPointerId(idx);
        switch (act) {
            case MotionEvent.ACTION_DOWN:
            case MotionEvent.ACTION_POINTER_DOWN: {
                float x = e.getX(idx), y = e.getY(idx);
                if(tapPanel(x,y)) break;
                Btn b = hit(x, y);
                if(edit){ if(b!=null){dragBtn=b;dragId=id;} break; }
                if (b != null && b.pointer < 0) {
                    b.pointer = id;
                    if ((b.bit == RT || b.bit == LT) && camPointer < 0 && fireAimPointer < 0) {
                        fireAimPointer = id; fireAimX = x; fireAimY = y; fireAimLast = e.getEventTime();
                    }
                    performHapticFeedback(vibrate&&b.bit==RT?HapticFeedbackConstants.LONG_PRESS:HapticFeedbackConstants.VIRTUAL_KEY);
                } else if (b == null) {
                    if (pendingPointer < 0) {
                        pendingPointer = id; pendingX0 = x; pendingY0 = y; pendingDownAt = e.getEventTime();
                    } else if (stickPointer < 0 && inStickZone(x, y)) {
                        stickPointer = id; stickX0 = stickX = x; stickY0 = stickY = y;
                    } else if (camPointer < 0 && !inStickZone(x, y)) {
                        camPointer = id; camX = x; camY = y; camDx = camDy = 0; camLast = e.getEventTime();
                    }
                }
                break;
            }
            case MotionEvent.ACTION_MOVE: {
                if(edit){ for(int i=0;i<e.getPointerCount();i++) if(e.getPointerId(i)==dragId&&dragBtn!=null){dragBtn.cx=e.getX(i);dragBtn.cy=e.getY(i);} break; }
                float slop = tapSlop();
                for (int i = 0; i < e.getPointerCount(); i++) {
                    int pid = e.getPointerId(i);
                    float x = e.getX(i), y = e.getY(i);
                    if (pid == pendingPointer) {
                        float dx = x - pendingX0, dy = y - pendingY0;
                        if (dx * dx + dy * dy >= slop * slop) {
                            pendingPointer = -1;
                            if (inStickZone(pendingX0, pendingY0) && stickPointer < 0) {
                                stickPointer = pid; stickX0 = pendingX0; stickY0 = pendingY0; stickX = x; stickY = y;
                            } else if (camPointer < 0) {
                                camPointer = pid; camX = x; camY = y; camDx = camDy = 0; camLast = e.getEventTime();
                                if (fireAimPointer >= 0) fireAimPointer = -1;
                            }
                        }
                    } else if (pid == stickPointer) {
                        stickX = x; stickY = y;
                    } else if (pid == camPointer) {
                        float dt = Math.max(6f, e.getEventTime() - camLast);
                        camDx = camDx * 0.45f + ((x - camX) / dt) * 0.55f;
                        camDy = camDy * 0.45f + ((y - camY) / dt) * 0.55f;
                        camX = x; camY = y; camLast = e.getEventTime();
                    } else if (pid == fireAimPointer && camPointer < 0) {
                        float dt = Math.max(6f, e.getEventTime() - fireAimLast);
                        camDx = camDx * 0.45f + ((x - fireAimX) / dt) * 0.55f;
                        camDy = camDy * 0.45f + ((y - fireAimY) / dt) * 0.55f;
                        fireAimX = x; fireAimY = y; fireAimLast = e.getEventTime();
                    }
                }
                break;
            }
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP:
            case MotionEvent.ACTION_CANCEL:
                if(edit){ if(dragBtn!=null&&id==dragId){prefs.edit().putFloat("btn_"+dragBtn.bit+"_x",dragBtn.cx/getWidth()).putFloat("btn_"+dragBtn.bit+"_y",dragBtn.cy/getHeight()).apply();dragBtn=null;dragId=-1;} break; }
                if (act == MotionEvent.ACTION_CANCEL) { reset(); break; }
                if (id == pendingPointer) {
                    pendingPointer = -1;
                    if (e.getEventTime() - pendingDownAt <= 260 && getWidth() > 0 && getHeight() > 0) {
                        listener.onTap(e.getX(idx) / getWidth(), e.getY(idx) / getHeight());
                    }
                }
                if (id == stickPointer) stickPointer = -1;
                if (id == camPointer) { camPointer = -1; camDx = camDy = 0; }
                if (id == fireAimPointer) { fireAimPointer = -1; if (camPointer < 0) { camDx = camDy = 0; } }
                for (Btn b : btns) if (b.pointer == id) b.pointer = -1;
                break;
        }
        report();
        invalidate();
        return true;
    }

    void reset() {
        stickPointer = camPointer = pendingPointer = fireAimPointer = -1;
        camDx = camDy = 0;
        for (Btn b : btns) b.pointer = -1;
        report();
        invalidate();
    }

    private static int clamp(float v) { return Math.max(-32767, Math.min(32767, Math.round(v))); }

    private void report() {
        int buttons = 0, lt = 0, rt = 0, lx = 0, ly = 0, rx = 0, ry = 0;
        for (Btn b : btns) {
            if (b.pointer < 0) continue;
            if (b.bit == LT) lt = 255; else if (b.bit == RT) rt = 255; else buttons |= b.bit;
        }
        if(aimFire&&rt>0) lt=255;
        if (stickPointer >= 0) {
            float r = stickRadius(), dx = (stickX - stickX0) / r, dy = (stickY - stickY0) / r;
            float len = (float) Math.hypot(dx, dy);
            if(len<deadzone){dx=dy=0;} else { float s=(Math.min(len,1f)-deadzone)/(1f-deadzone)/len; dx*=s; dy*=s; }
            lx = clamp(dx * 32767f); ly = clamp(-dy * 32767f);
        }
        if (camPointer >= 0 || fireAimPointer >= 0) {
            rx=clamp(camDx/0.55f*32767f); ry=clamp((invert?camDy:-camDy)/0.55f*32767f);
        }
        if (buttons != lastButtons || lt != lastLt || rt != lastRt || lx != lastLx || ly != lastLy || rx != lastRx || ry != lastRy) {
            lastButtons = buttons; lastLt = lt; lastRt = rt; lastLx = lx; lastLy = ly; lastRx = rx; lastRy = ry;
            listener.onPad(buttons, lt, rt, lx, ly, rx, ry);
        }
        if ((camPointer >= 0 || fireAimPointer >= 0) && (camDx != 0 || camDy != 0)) {
            removeCallbacks(decay); postDelayed(decay, 35);
        }
    }

    private final Runnable decay = () -> {
        if (camPointer < 0 && fireAimPointer < 0) return;
        camDx *= 0.55f; camDy *= 0.55f;
        if (Math.abs(camDx) < 0.02f && Math.abs(camDy) < 0.02f) { camDx = camDy = 0; }
        report();
    };

    @Override protected void onDraw(Canvas c) {
        float h = getHeight();
        for (Btn b : btns) {
            boolean on = b.pointer >= 0;
            fill.setColor(on ? Color.argb((int)(175*btnAlpha), Color.red(b.color), Color.green(b.color), Color.blue(b.color)) : Color.argb((int)(56*btnAlpha),20,24,30));
            c.drawCircle(b.cx, b.cy, b.r, fill);
            ring.setColor(Color.argb((int)((on?245:155)*btnAlpha), Color.red(b.color), Color.green(b.color), Color.blue(b.color)));
            c.drawCircle(b.cx, b.cy, b.r, ring);
            text.setColor(on ? Color.WHITE : Color.argb(0xEE, 0xFF, 0xFF, 0xFF));
            text.setTextSize(h * (b.label.length() > 2 ? 0.022f : 0.038f));
            c.drawText(b.label, b.cx, b.cy + text.getTextSize() * 0.36f, text);
        }
        if (stickPointer >= 0) {
            float r = stickRadius();
            fill.setColor(Color.argb(46, 255, 255, 255)); c.drawCircle(stickX0, stickY0, r, fill);
            ring.setColor(Color.argb(155, 255, 255, 255)); c.drawCircle(stickX0, stickY0, r, ring);
            float dx = stickX - stickX0, dy = stickY - stickY0, len = (float) Math.hypot(dx, dy);
            if (len > r) { dx = dx / len * r; dy = dy / len * r; }
            fill.setColor(Color.argb(165, 255, 255, 255)); c.drawCircle(stickX0 + dx, stickY0 + dy, r * 0.42f, fill);
        } else {
            float r = stickRadius() * 0.85f, cx = h * 0.25f, cy = h * 0.78f;
            ring.setColor(Color.argb(65, 255, 255, 255)); c.drawCircle(cx, cy, r, ring);
            fill.setColor(Color.argb(55, 255, 255, 255)); c.drawCircle(cx, cy, r * 0.35f, fill);
        }
        drawPanel(c);
    }

    private int[] rows(){ if(page==1) return new int[]{-3,-4,-5,-1};
      if(page==2) return new int[]{6,7,8,9,10,11,12,13,14,15,16,18,-1};
      if(page==3) return new int[]{1,2,3,4,5,17,-1};
      return new int[]{0,19,-2,-1}; }
    private String rowText(int r){ if(r==-1) return page==1?"Tutup":"< Kembali";
      if(r==-2) return "Exit"; if(r==-3) return "Kontrol >"; if(r==-4) return "Grafik >"; if(r==-5) return "Sistem >";
      String[] vals=Launcher.SETTING_VALS[r].split("\\|"); String[] labs=S.list(Launcher.SETTING_VAL_LABELS[r]);
      String cur=Launcher.get(prefs,Launcher.SETTING_KEYS[r]); int i=0;
      for(int k=0;k<vals.length;k++) if(vals[k].equals(cur)) i=k;
      return S.t(Launcher.SETTING_LABELS[r])+": "+labs[Math.min(i,labs.length-1)]; }
    private void reloadLive(){ invert="1".equals(Launcher.get(prefs,"invert_look"));
      aimFire="1".equals(Launcher.get(prefs,"aim_fire")); vibrate="1".equals(Launcher.get(prefs,"vibrate"));
      edit="1".equals(Launcher.get(prefs,"edit_layout"));
      btnSize=Float.parseFloat(Launcher.get(prefs,"btn_size")); btnAlpha=Float.parseFloat(Launcher.get(prefs,"btn_alpha"));
      deadzone=Float.parseFloat(Launcher.get(prefs,"deadzone"));
      for(Btn b:btns) b.r=b.fr*getHeight()*btnSize; }
    private boolean tapPanel(float x,float y){ float h=getHeight(),w=getWidth();
      float gx=w/2f,gy=h*0.08f,gr=h*0.05f;
      if((x-gx)*(x-gx)+(y-gy)*(y-gy)<=gr*gr){ page=page==0?1:0; reset(); return true; }
      if(page==0) return false;
      int[] rs=rows(); float rh=Math.min(h*0.085f,h*0.86f/rs.length),pw=w*0.54f,px=(w-pw)/2f,py=(h-rh*rs.length)/2f;
      if(x<px||x>px+pw||y<py||y>py+rh*rs.length) return true;
      int r=rs[(int)((y-py)/rh)];
      if(r==-1) page=page==1?0:1; else if(r==-2) listener.onExit();
      else if(r==-3) page=2; else if(r==-4) page=3; else if(r==-5) page=4;
      else { String key=Launcher.SETTING_KEYS[r]; String[] vals=Launcher.SETTING_VALS[r].split("\\|");
        String cur=Launcher.get(prefs,key); int i=0;
        for(int k=0;k<vals.length;k++) if(vals[k].equals(cur)) i=k;
        prefs.edit().putString(key,vals[(i+1)%vals.length]).apply(); reloadLive(); }
      invalidate(); return true; }
    private void drawPanel(Canvas c){ float h=getHeight(),w=getWidth();
      fill.setColor(Color.argb(150,10,14,20)); c.drawCircle(w/2f,h*0.08f,h*0.05f,fill);
      ring.setColor(Color.argb(200,255,255,255)); c.drawCircle(w/2f,h*0.08f,h*0.05f,ring);
      text.setColor(Color.WHITE); text.setTextSize(h*0.04f);
      c.drawText("\u2699",w/2f,h*0.08f+text.getTextSize()*0.36f,text);
      if(page==0) return;
      fill.setColor(Color.argb(185,0,0,0)); c.drawRect(0,0,w,h,fill);
      int[] rs=rows(); float rh=Math.min(h*0.085f,h*0.86f/rs.length),pw=w*0.54f,px=(w-pw)/2f,py=(h-rh*rs.length)/2f;
      for(int i=0;i<rs.length;i++){ fill.setColor(Color.argb(230,16,24,34));
        c.drawRoundRect(px,py+i*rh+3,px+pw,py+(i+1)*rh-3,rh*0.35f,rh*0.35f,fill);
        ring.setColor(Color.argb(160,120,180,220));
        c.drawRoundRect(px,py+i*rh+3,px+pw,py+(i+1)*rh-3,rh*0.35f,rh*0.35f,ring);
        text.setColor(rs[i]==-2?Color.rgb(255,110,100):Color.WHITE); text.setTextSize(rh*0.42f);
        c.drawText(rowText(rs[i]),w/2f,py+i*rh+rh*0.64f,text); } }
}
