package ro.cobrabm.fexdroid;

import android.app.Activity;
import android.app.Dialog;
import android.content.res.ColorStateList;
import android.graphics.*;
import android.graphics.drawable.Drawable;
import android.view.*;
import android.widget.*;
import java.util.function.IntConsumer;

/** Controller-friendly, scrollable pause-menu panels. */
final class NordicPanel {
    private final Activity host;
    private final Dialog dialog;
    private final LinearLayout body;
    private final TextView title;
    private static final int GOLD=0xffdfbf88, ICE=0xffeff7f7;
    private int dp(int n){return Math.round(n*host.getResources().getDisplayMetrics().density);}

    private Drawable plate(int base,int stroke,int cut) {
        return new Drawable(){
            final Paint paint=new Paint(Paint.ANTI_ALIAS_FLAG);
            final Path path=new Path();
            @Override protected void onBoundsChange(Rect b) {
                float l=b.left+1,t=b.top+1,r=b.right-1,d=b.bottom-1,c=dp(cut);
                path.reset();
                path.moveTo(l+c,t);path.lineTo(r-c,t);path.lineTo(r,t+c);
                path.lineTo(r,d-c);path.lineTo(r-c,d);path.lineTo(l+c,d);
                path.lineTo(l,d-c);path.lineTo(l,t+c);path.close();
            }
            @Override public void draw(Canvas canvas){
                boolean focus=false;
                for(int state:getState()) if(state==android.R.attr.state_focused ||
                    state==android.R.attr.state_pressed) focus=true;
                paint.setStyle(Paint.Style.FILL);paint.setColor(focus?0xff27566a:base);
                canvas.drawPath(path,paint);
                paint.setStyle(Paint.Style.STROKE);paint.setStrokeWidth(focus?dp(2):dp(1));
                paint.setColor(focus?ICE:stroke);canvas.drawPath(path,paint);
            }
            @Override public boolean isStateful(){return true;}
            @Override protected boolean onStateChange(int[] state){invalidateSelf();return true;}
            @Override public void setAlpha(int a){paint.setAlpha(a);}
            @Override public void setColorFilter(ColorFilter f){paint.setColorFilter(f);}
            @Override public int getOpacity(){return PixelFormat.TRANSLUCENT;}
        };
    }

    private NordicPanel(Activity a, CharSequence heading) {
        host=a;
        dialog=new Dialog(a,android.R.style.Theme_Material_Dialog_NoActionBar);
        dialog.requestWindowFeature(Window.FEATURE_NO_TITLE);
        dialog.setCanceledOnTouchOutside(true);
        dialog.getWindow().setBackgroundDrawableResource(android.R.color.transparent);
        LinearLayout frame=new LinearLayout(a);
        frame.setOrientation(LinearLayout.VERTICAL);
        frame.setBackground(plate(0xfc0a1b25,0xffa68b60,14));
        frame.setPadding(dp(16),dp(12),dp(16),dp(14));
        title=new TextView(a);
        title.setText(heading);title.setTextColor(GOLD);title.setTextSize(18);
        title.setTypeface(Typeface.SERIF,Typeface.BOLD);
        title.setGravity(Gravity.CENTER);title.setAccessibilityHeading(true);
        title.setPadding(0,dp(3),0,dp(7));
        frame.addView(title,new LinearLayout.LayoutParams(-1,-2));
        ScrollView scroll=new ScrollView(a);
        body=new LinearLayout(a);
        body.setOrientation(LinearLayout.VERTICAL);
        scroll.addView(body);
        frame.addView(scroll,new LinearLayout.LayoutParams(-1,-2));
        dialog.setContentView(frame);
    }
    private void show(){
        if(host.isFinishing() || host.isDestroyed())return;
        dialog.show();
        int width=Math.min(dp(414),host.getResources().getDisplayMetrics().widthPixels-dp(32));
        dialog.getWindow().setLayout(width,WindowManager.LayoutParams.WRAP_CONTENT);
    }
    private TextView row(CharSequence label, boolean active, Runnable action){
        TextView v=new TextView(host);
        v.setText(label);v.setTextColor(active?GOLD:ICE);v.setTextSize(16);
        v.setTypeface(Typeface.DEFAULT,active?Typeface.BOLD:Typeface.NORMAL);
        v.setMinHeight(dp(48));v.setGravity(Gravity.CENTER_VERTICAL);
        v.setPadding(dp(16),dp(8),dp(16),dp(8));
        v.setBackground(plate(active?0xff1e495b:0xff102b39,active?GOLD:0xff365261,7));
        v.setSelected(active);v.setFocusable(true);
        v.setOnClickListener(view->{dialog.dismiss();action.run();});
        LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(-1,-2);
        lp.topMargin=dp(5);body.addView(v,lp);
        return v;
    }
    static void choose(Activity a,CharSequence title,String[] names,int selected,IntConsumer select){
        NordicPanel p=new NordicPanel(a,title);
        for(int i=0;i<names.length;i++){
            final int index=i;
            TextView row=p.row(names[i],i==selected,()->select.accept(index));
            if(i==selected)row.requestFocus();
        }
        p.show();
    }
    static void confirm(Activity a,String title,String message,String yes,Runnable action){
        NordicPanel p=new NordicPanel(a,title);
        if(message!=null){
            TextView info=new TextView(a);
            info.setText(message);info.setTextColor(ICE);info.setGravity(Gravity.CENTER);
            info.setPadding(0,0,0,p.dp(8));p.body.addView(info);
        }
        p.row(a.getString(android.R.string.cancel),false,()->{}).requestFocus();
        p.row(yes,false,action);
        p.show();
    }
    static void opacity(Activity a,int current,IntConsumer save){
        String label=UiText.get(a,"Transparency");
        NordicPanel p=new NordicPanel(a,label+"   "+current+"%");
        SeekBar slider=new SeekBar(a);
        slider.setMax(90);slider.setProgress(current);
        slider.setProgressTintList(ColorStateList.valueOf(GOLD));
        slider.setThumbTintList(ColorStateList.valueOf(GOLD));
        slider.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener(){
            public void onProgressChanged(SeekBar s,int v,boolean user){p.title.setText(label+"   "+v+"%");}
            public void onStartTrackingTouch(SeekBar s){}
            public void onStopTrackingTouch(SeekBar s){}
        });
        p.body.addView(slider,new LinearLayout.LayoutParams(-1,p.dp(48)));
        p.row(a.getString(android.R.string.ok),true,()->save.accept(slider.getProgress()));
        p.row(a.getString(android.R.string.cancel),false,()->{});
        p.show();
    }
}
