package dev.ilustudio.test;

import android.os.Bundle;
import android.os.Build;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;

public class MainActivity extends android.app.NativeActivity
{
	private volatile boolean firstFrameRendered = false;

	static
	{
		// Here we can load libraries before onCreate is invoked
	}

	@Override
	protected void onCreate(Bundle savedInstanceState)
	{
		super.onCreate(savedInstanceState);

		// For older android versions (SDK < 28 / Android < 9) tell the OS to render even in the space under status/navigation bar
		if (Build.VERSION.SDK_INT >= 28)
		{
			WindowManager.LayoutParams attributes = getWindow().getAttributes();
			attributes.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
			getWindow().setAttributes(attributes);
		}

		// The splash screen stays until the window draws its first frame. NativeActivity
		// reports its window as drawn right away, so cancel the window draws (they are
		// retried every frame) until native code has rendered its first frame.
		findViewById(android.R.id.content).getViewTreeObserver().addOnPreDrawListener(() -> firstFrameRendered);
	}

	@Override
	public void onWindowFocusChanged(boolean hasFocus)
	{
		super.onWindowFocusChanged(hasFocus);

		// System bars are hidden every time the application gains focus
		if (hasFocus)
		{
			hideSystemBars();
		}
	}

	@SuppressWarnings("deprecation")
	private void hideSystemBars()
	{
		Window window = getWindow();
		if (Build.VERSION.SDK_INT >= 30)
		{
			window.setDecorFitsSystemWindows(false);
			WindowInsetsController controller = window.getInsetsController();
			controller.hide(WindowInsets.Type.systemBars());
			controller.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
		}
		else
		{
			window.getDecorView().setSystemUiVisibility(
					View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY |
					View.SYSTEM_UI_FLAG_FULLSCREEN |
					View.SYSTEM_UI_FLAG_HIDE_NAVIGATION |
					View.SYSTEM_UI_FLAG_LAYOUT_STABLE |
					View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN |
					View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
		}
	}

	// Called from native code once the first frame has been rendered
	public void onFirstFrameRendered()
	{
		firstFrameRendered = true;
	}
}
