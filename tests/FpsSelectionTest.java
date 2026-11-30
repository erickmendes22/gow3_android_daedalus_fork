import ro.cobrabm.fexdroid.FpsSelection;
public final class FpsSelectionTest {
    private static void check(boolean b) { if(!b)throw new AssertionError(); }
    public static void main(String[] args) {
        for(String target:new String[]{"30","60","120","240"}) {
            var config=FpsSelection.settings(target);
            check(config.get("fps_limit").equals(target));
            check(config.get("engine_fps").equals(target.equals("30")?"60":target));
            check(config.get("vsync").equals("0"));
            check(FpsSelection.selected(config).equals(target));
        }
        check(FpsSelection.selected("0","240").equals("240"));
        check(FpsSelection.selected("240","120").equals("240"));
        check(FpsSelection.selected(null,"120").equals("60"));
        System.out.println("FPS selection policy verified");
    }
}
