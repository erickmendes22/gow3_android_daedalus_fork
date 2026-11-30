package ro.cobrabm.fexdroid;

/** Pure geometry and visibility policy for the two independent layouts. */
final class ControllerGeometry {
    static final String[] NAMES={
        "l2","l1","touchpad","options","r1","r2",
        "up","left","right","down","triangle","circle","cross","square",
        "leftstick","rage","weapons","rightstick","l3","r3"
    };
    // The approved action layout retains the existing preference namespace.
    static final float[][] ACTION={
        {288,106},{134,106},{548,83},{640,83},{1008,150},{1164,150},
        {364,211},{308,267},{420,267},{364,323},
        {1198,350},{1057,492},{1198,492},{1071,316},
        {179,449},{640,488},{364,267},{1008,408},{100,430},{1180,430}
    };
    // A conventional pad: shoulder pairs, four-way D-pad, face-button diamond,
    // fixed independent left/right analog sticks and separate L3/R3 clicks.
    static final float[][] CLASSIC={
        {100,80},{240,80},{550,66},{730,66},{1040,80},{1180,80},
        {170,167},{114,223},{226,223},{170,279},
        {1110,167},{1166,223},{1110,279},{1054,223},
        {270,444},{640,488},{364,267},{1010,444},{105,435},{1175,435}
    };
    static String key(boolean classic,String axis,String name) {
        return (classic?"gow3_classic_v300_":"gow3_mobile_v218_")+axis+"_"+name;
    }
    static boolean hidden(boolean classic,String name) {
        return classic ? ("rage".equals(name)||"weapons".equals(name))
                : ("l3".equals(name)||"r3".equals(name));
    }
    static boolean direction(String name) {
        return "up".equals(name)||"left".equals(name)||"right".equals(name)||"down".equals(name);
    }
    static boolean directionVisible(boolean classic,boolean editing,boolean modal,boolean weapons) {
        return classic||editing||modal||weapons;
    }
    private ControllerGeometry() {}
}
