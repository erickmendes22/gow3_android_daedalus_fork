package ro.cobrabm.fexdroid;

import android.content.*;
import android.graphics.*;
import android.view.*;
import android.util.SparseArray;
import com.gow3.android.R;
import java.util.LinkedHashSet;

/** Coordinates from the 1280 x 576 action layout, scaled independently of render size. */
final class ActionPad extends View {
    private static final String[] KEYS={"l1","l2","touchpad","options","r1","r2","dpad",
        "leftstick","rage","rightstick","square","triangle","circle","cross","l3","r3"};
    private static final String[] LABEL={"L1","L2","","","R1","R2","","","L3 + R3","","□","△","○","×","L3","R3"};
    private static final int[] ART={R.drawable.pad_l1,R.drawable.pad_l2,0,
        R.drawable.pad_options,0,R.drawable.pad_r2,R.drawable.pad_dpad,
        R.drawable.pad_leftstick,R.drawable.pad_rage,R.drawable.pad_rightstick,0,
        0,R.drawable.pad_circle,R.drawable.pad_cross,0,0};
    private static final int[][] POS={{134,106,48},{288,106,48},{548,83,36},{640,83,36},
        {1008,150,48},{1164,150,54},{364,267,64},{179,449,76},{640,488,50},{890,404,72},
        {1064,303,47},{1198,343,47},{1064,492,47},{1198,492,53},{328,447,34},{748,405,34}};
    private final Bitmap[] images=new Bitmap[KEYS.length];
    private final float[] x=new float[KEYS.length], y=x.clone(), size=x.clone();
    private final Paint paint=new Paint(Paint.ANTI_ALIAS_FLAG|Paint.FILTER_BITMAP_FLAG);
    private final RectF rect=new RectF();
    private final SharedPreferences prefs;
    private final PadBridge pad;
    private final LinkedHashSet<String> pressed=new LinkedHashSet<>();
    private static class Finger { int key; float x,y; boolean click; }
    private final SparseArray<Finger> fingers=new SparseArray<>();
    private final long[] taps=new long[KEYS.length];
    private float scale=1, span,initial;
    private int drag=-1;
    private boolean editing;
    private Runnable done;
    ActionPad(Context c,PadBridge p){
        super(c); pad=p; prefs=c.getSharedPreferences("gow3",0);
        for(int i=0;i<KEYS.length;i++) {
            if (KEYS[i].equals("l3") || KEYS[i].equals("r3")) continue;
            images[i]=ART[i]==0?PadSymbols.make(KEYS[i]):BitmapFactory.decodeResource(getResources(),ART[i]);
        }
        paint.setTypeface(Typeface.DEFAULT_BOLD); paint.setTextAlign(Paint.Align.CENTER);
        load();
    }
    private void load(){
        for(int i=0;i<KEYS.length;i++){
            String k="action18_"+KEYS[i];
            x[i]=prefs.getFloat(k+"x",POS[i][0]/1280f);
            y[i]=prefs.getFloat(k+"y",POS[i][1]/576f);
            size[i]=prefs.getFloat(k+"s",1f);
        }
        invalidate();
    }
    void resetLayout(){
        SharedPreferences.Editor e=prefs.edit();
        for(String k:KEYS)for(String a:new String[]{"x","y","s"})e.remove("action18_"+k+a);
        e.apply(); release(); load();
    }
    void edit(Runnable callback){release();editing=true;done=callback;invalidate();}
    void release(){fingers.clear();drag=-1;span=0;java.util.Arrays.fill(taps,0);send();}
    @Override protected void onSizeChanged(int w,int h,int oldW,int oldH){
        scale=Math.max(.01f,Math.min(w/1280f,h/576f));
    }
    private float radius(int i){return POS[i][2]*scale*size[i];}
    private float cx(int i){return Math.max(radius(i),Math.min(getWidth()-radius(i),x[i]*getWidth()));}
    private float cy(int i){return Math.max(radius(i),Math.min(getHeight()-radius(i)-20*scale,y[i]*getHeight()));}
    private int hit(float px,float py){
        int best=-1;float dist=1.08f;
        for(int i=0;i<KEYS.length;i++){
            float d=(float)Math.hypot(px-cx(i),py-cy(i))/radius(i);
            if(d<dist){best=i;dist=d;}
        }
        return best;
    }
    private int axis(float v){return Math.max(0,Math.min(255,Math.round(128+v*166)));}
    private void send(){
        pressed.clear();int lx=128,ly=128,rx=128,ry=128;boolean l=false,r=false;
        for(int j=0;j<fingers.size();j++){
            Finger f=fingers.valueAt(j);int i=f.key;
            float dx=(f.x-cx(i))/radius(i),dy=(f.y-cy(i))/radius(i);
            switch(KEYS[i]){
            case "leftstick":l=true;lx=axis(dx);ly=axis(dy);if(f.click)pressed.add("l3");break;
            case "rightstick":r=true;rx=axis(dx);ry=axis(dy);if(f.click)pressed.add("r3");break;
            case "dpad":
                if(Math.max(Math.abs(dx),Math.abs(dy))>.12f)
                    pressed.add(Math.abs(dx)>Math.abs(dy)?(dx<0?"left":"right"):(dy<0?"up":"down"));
                break;
            case "rage":pressed.add("l3");pressed.add("r3");break;
            case "touchpad":pressed.add("touchpad_right");break;
            case "square":case "triangle":
                pressed.add(prefs.getBoolean("swap_square_triangle",false)?
                    (KEYS[i].equals("square")?"triangle":"square"):KEYS[i]);break;
            default:pressed.add(KEYS[i]);
            }
        }
        pad.virtual(pressed,lx,ly,rx,ry,l,r,pressed.contains("l2")?255:0,pressed.contains("r2")?255:0);
        invalidate();
    }
    private void save(){
        if(drag<0)return;
        String k="action18_"+KEYS[drag];
        prefs.edit().putFloat(k+"x",x[drag]).putFloat(k+"y",y[drag]).putFloat(k+"s",size[drag]).apply();
        drag=-1;span=0;
    }
    @Override public boolean onTouchEvent(MotionEvent e){
        int a=e.getActionMasked(),i=e.getActionIndex(),id=e.getPointerId(i);
        float px=e.getX(i),py=e.getY(i);
        if(a==MotionEvent.ACTION_CANCEL){release();if(editing)load();return true;}
        if(editing){
            if(a==MotionEvent.ACTION_DOWN){
                if(Math.abs(px-getWidth()/2f)<110*scale && py<65*scale){
                    editing=false;invalidate();if(done!=null)done.run();done=null;return true;
                }
                drag=hit(px,py);
            }else if(drag>=0 && e.getPointerCount()>1){
                float s=(float)Math.hypot(e.getX(0)-e.getX(1),e.getY(0)-e.getY(1));
                if(span==0){span=Math.max(1,s);initial=size[drag];}
                size[drag]=Math.max(.55f,Math.min(1.8f,initial*s/span));
                if(a==MotionEvent.ACTION_POINTER_UP)save();
            }else if(drag>=0&&a==MotionEvent.ACTION_MOVE){
                x[drag]=px/getWidth();y[drag]=py/getHeight();
            }else if(a==MotionEvent.ACTION_UP)save();
            invalidate();return true;
        }
        if(a==MotionEvent.ACTION_DOWN||a==MotionEvent.ACTION_POINTER_DOWN){
            int key=hit(px,py);if(key<0)return true;
            Finger f=new Finger();f.key=key;f.x=px;f.y=py;
            f.click=taps[key]!=0 && e.getEventTime()-taps[key]<300;
            taps[key]=f.click?0:e.getEventTime();fingers.put(id,f);
        }else if(a==MotionEvent.ACTION_UP||a==MotionEvent.ACTION_POINTER_UP)fingers.remove(id);
        else if(a==MotionEvent.ACTION_MOVE)for(int n=0;n<e.getPointerCount();n++){
            Finger f=fingers.get(e.getPointerId(n));if(f!=null){f.x=e.getX(n);f.y=e.getY(n);}
        }
        send();return true;
    }
    @Override protected void onDraw(Canvas c){
        int alpha=255*(100-prefs.getInt("pad_transparency",25))/100;
        for(int i=0;i<KEYS.length;i++){
            float a=cx(i),b=cy(i),r=radius(i);Finger f=null;
            for(int j=0;j<fingers.size();j++)if(fingers.valueAt(j).key==i)f=fingers.valueAt(j);
            rect.set(a-r,b-r,a+r,b+r);
            paint.setColor(0xffffefcb);paint.setAlpha(f!=null||editing?255:alpha);
            if (KEYS[i].equals("l3") || KEYS[i].equals("r3")) {
                int opacity=f!=null||editing?255:alpha;
                paint.setColor(f==null?0xff12222c:0xff225975);
                paint.setAlpha(opacity*3/4);
                c.drawCircle(a,b,r,paint);
                paint.setColor(0xffe5c28b);paint.setAlpha(opacity);
                paint.setStyle(Paint.Style.STROKE);paint.setStrokeWidth(2*scale);
                c.drawCircle(a,b,r,paint);
                paint.setStyle(Paint.Style.FILL);paint.setTextSize(.62f*r);
                c.drawText(LABEL[i],a,b-(paint.ascent()+paint.descent())/2,paint);
                continue;
            }
            c.drawBitmap(images[i],null,rect,paint);
            paint.setTextSize(15*scale);c.drawText(LABEL[i],a,b+r+17*scale,paint);
            if(f!=null&&KEYS[i].endsWith("stick")){
                float dx=f.x-a,dy=f.y-b,t=Math.max(1,(float)Math.hypot(dx,dy)/(.72f*r));
                paint.setColor(0xafa6e3f2);c.drawCircle(a+dx/t,b+dy/t,.23f*r,paint);
            }
        }
        if(editing){
            float mid=getWidth()/2f;
            rect.set(mid-110*scale,0,mid+110*scale,65*scale);
            paint.setColor(0xff143444);c.drawRoundRect(rect,12,12,paint);
            paint.setColor(0xffffdf9a);paint.setTextSize(21*scale);
            c.drawText(getResources().getString(android.R.string.ok),mid,40*scale,paint);
        }
    }
}
