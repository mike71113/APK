package com.mike71113.glassbound;

import android.app.Activity;
import android.content.Context;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.opengl.GLES20;
import android.opengl.GLSurfaceView;
import android.opengl.Matrix;
import android.os.Bundle;
import android.view.MotionEvent;
import android.view.View;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.FloatBuffer;
import java.util.ArrayList;
import java.util.Iterator;
import java.util.List;
import java.util.Random;

public class MainActivity extends Activity implements SensorEventListener {
    private GameView game;
    private SensorManager sensors;
    private float yaw;
    private float yawOrigin;
    private boolean hasYawOrigin;

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().getDecorView().setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                        | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                        | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN);
        sensors = (SensorManager) getSystemService(Context.SENSOR_SERVICE);
        game = new GameView(this);
        setContentView(game);
    }

    @Override protected void onResume() {
        super.onResume();
        if (game != null) game.onResume();
        if (sensors != null) {
            Sensor rotation = sensors.getDefaultSensor(Sensor.TYPE_GAME_ROTATION_VECTOR);
            if (rotation == null) rotation = sensors.getDefaultSensor(Sensor.TYPE_ROTATION_VECTOR);
            if (rotation != null) sensors.registerListener(this, rotation, SensorManager.SENSOR_DELAY_GAME);
        }
    }

    @Override protected void onPause() {
        if (sensors != null) sensors.unregisterListener(this);
        if (game != null) game.onPause();
        super.onPause();
    }

    @Override public void onSensorChanged(SensorEvent event) {
        float[] orientation = new float[3];
        SensorManager.getOrientation(event.values.length >= 9
                ? event.values : rotationMatrix(event.values), orientation);
        if (!hasYawOrigin) {
            yawOrigin = orientation[0];
            hasYawOrigin = true;
        }
        yaw = orientation[0] - yawOrigin;
        if (game != null) game.renderer.setHeadYaw(yaw);
    }

    private float[] rotationMatrix(float[] vector) {
        float[] matrix = new float[9];
        SensorManager.getRotationMatrixFromVector(matrix, vector);
        return matrix;
    }

    @Override public void onAccuracyChanged(Sensor sensor, int accuracy) { }

    private static final class GameView extends GLSurfaceView {
        final GameRenderer renderer;
        private float downX, downY;
        private boolean moving;

        GameView(Context context) {
            super(context);
            setEGLContextClientVersion(2);
            setEGLConfigChooser(8, 8, 8, 8, 16, 0);
            renderer = new GameRenderer(context);
            setRenderer(renderer);
            setRenderMode(GLSurfaceView.RENDERMODE_CONTINUOUSLY);
            setFocusable(true);
        }

        @Override public boolean onTouchEvent(MotionEvent event) {
            float x = event.getX(), y = event.getY();
            switch (event.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    downX = x;
                    downY = y;
                    moving = x < getWidth() * 0.48f;
                    if (moving) renderer.move(0, 0);
                    return true;
                case MotionEvent.ACTION_MOVE:
                    if (moving) {
                        renderer.move((x - downX) / (getWidth() * 0.19f),
                                (downY - y) / (getHeight() * 0.30f));
                    }
                    return true;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    if (moving) renderer.move(0, 0);
                    else if (event.getActionMasked() == MotionEvent.ACTION_UP) renderer.punch();
                    moving = false;
                    return true;
                default:
                    return true;
            }
        }
    }

    private static final class GameRenderer implements GLSurfaceView.Renderer {
        private final Game game = new Game();
        private final Shape shape = new Shape();
        private final float[] projection = new float[16];
        private final float[] view = new float[16];
        private final float[] model = new float[16];
        private final float[] vp = new float[16];
        private int width, height;
        private float headYaw, moveX, moveY;
        private long previous;

        GameRenderer(Context context) { }

        synchronized void setHeadYaw(float value) { headYaw = value; }
        synchronized void move(float x, float y) {
            float length = (float) Math.sqrt(x * x + y * y);
            if (length > 1) { x /= length; y /= length; }
            moveX = x;
            moveY = y;
        }
        synchronized void punch() { game.attack = true; }

        @Override public void onSurfaceCreated(javax.microedition.khronos.opengles.GL10 gl,
                                                javax.microedition.khronos.egl.EGLConfig config) {
            GLES20.glClearColor(1f, 1f, 1f, 1f);
            GLES20.glEnable(GLES20.GL_DEPTH_TEST);
            GLES20.glEnable(GLES20.GL_BLEND);
            GLES20.glBlendFunc(GLES20.GL_SRC_ALPHA, GLES20.GL_ONE_MINUS_SRC_ALPHA);
            shape.initialize();
        }

        @Override public void onSurfaceChanged(javax.microedition.khronos.opengles.GL10 gl, int w, int h) {
            width = w;
            height = h;
            GLES20.glViewport(0, 0, w, h);
        }

        @Override public synchronized void onDrawFrame(javax.microedition.khronos.opengles.GL10 gl) {
            long now = System.nanoTime();
            float dt = previous == 0 ? 0.016f : Math.min(0.05f, (now - previous) / 1_000_000_000f);
            previous = now;
            game.update(dt, moveX, moveY, headYaw);
            GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT | GLES20.GL_DEPTH_BUFFER_BIT);
            int eyeWidth = Math.max(1, width / 2);
            for (int eye = 0; eye < 2; eye++) {
                GLES20.glViewport(eye * eyeWidth, 0, eyeWidth, height);
                Matrix.perspectiveM(projection, 0, 76f, (float) eyeWidth / Math.max(1, height), 0.08f, 60f);
                float eyeOffset = eye == 0 ? -0.032f : 0.032f;
                float facing = headYaw;
                float camX = game.playerX - (float) Math.sin(facing) * 2.8f + (float) Math.cos(facing) * eyeOffset;
                float camZ = game.playerZ - (float) Math.cos(facing) * 2.8f - (float) Math.sin(facing) * eyeOffset;
                Matrix.setLookAtM(view, 0, camX, game.playerY + 1.15f, camZ,
                        game.playerX, game.playerY + 0.8f, game.playerZ, 0, 1, 0);
                Matrix.multiplyMM(vp, 0, projection, 0, view, 0);
                drawWorld();
            }
        }

        private void drawWorld() {
            // White architecture; the pale edge tint is only a depth cue against the white sky.
            box(0, -0.16f, 0, 18, 0.12f, 18, 0.94f, 0.94f, 0.94f, 1);
            box(0, 3.8f, 0, 18, 0.10f, 18, 0.98f, 0.98f, 0.98f, 1);
            box(-8.8f, 1.8f, 0, 0.12f, 3.8f, 18, 0.96f, 0.96f, 0.96f, 1);
            box(8.8f, 1.8f, 0, 0.12f, 3.8f, 18, 0.96f, 0.96f, 0.96f, 1);
            box(0, 1.8f, -8.8f, 18, 3.8f, 0.12f, 0.96f, 0.96f, 0.96f, 1);
            drawLevelFeatures();
            drawStick(game.playerX, game.playerY, game.playerZ, 0.0f, 0f, 0f, 0f);
            for (Enemy enemy : game.enemies) {
                if (!enemy.shattered) drawStick(enemy.x, enemy.y, enemy.z, enemy.angle, 0.88f, 0.02f, 0.02f);
            }
            for (Shard shard : game.shards) {
                line(shard.x, shard.y, shard.z, shard.x + shard.vx * 0.12f,
                        shard.y + shard.vy * 0.12f, shard.z + shard.vz * 0.12f,
                        0.95f, 0.04f, 0.04f, 0.75f);
            }
            for (Item item : game.items) {
                if (!item.held) {
                    if (item.type == 0) box(item.x, item.y, item.z, 0.20f, 0.20f, 0.75f, 0, 0, 0, 1);
                    else box(item.x, item.y, item.z, 0.25f, 0.25f, 0.25f, 0, 0, 0, 1);
                } else {
                    line(game.playerX, game.playerY + 0.9f, game.playerZ,
                            game.playerX + (float) Math.sin(game.playerAngle) * 0.9f,
                            game.playerY + 0.9f, game.playerZ + (float) Math.cos(game.playerAngle) * 0.9f,
                            0, 0, 0, 1);
                }
            }
        }

        private void drawLevelFeatures() {
            if (game.level == 0) {
                // Air arena: floating white platforms with open sky beyond the arena rails.
                for (int i = 0; i < 4; i++) box(-5 + i * 3.2f, 1.25f + (i % 2) * 0.45f,
                        -3.2f, 1.7f, 0.16f, 1.5f, 0.98f, 0.98f, 0.98f, 1);
            } else if (game.level == 1) {
                // Water arena: low platforms and buoyant enemies.
                for (int i = 0; i < 5; i++) box(-6.0f + i * 3f, 0.55f, -3.7f, 1.1f, 0.12f, 1.1f,
                        0.97f, 0.97f, 0.97f, 1);
                box(0, 1.55f, -7.3f, 16, 0.08f, 0.08f, 0.93f, 0.93f, 0.93f, 1);
            } else {
                // Sewer arena: white pipe runs, pillars, and low overhead channels.
                box(0, 2.9f, -5.6f, 10, 0.45f, 0.45f, 0.94f, 0.94f, 0.94f, 1);
                for (int i = 0; i < 4; i++) {
                    float x = -5.5f + i * 3.6f;
                    box(x, 1.5f, -4.4f, 0.30f, 3f, 0.30f, 0.94f, 0.94f, 0.94f, 1);
                }
            }
        }

        private void drawStick(float x, float y, float z, float angle, float r, float g, float b) {
            float sin = (float) Math.sin(angle), cos = (float) Math.cos(angle);
            float alpha = r > 0 ? 0.78f : 1f;
            float hipY = y + 0.68f, shoulderY = y + 1.15f;
            line(x, y + 0.12f, z, x, hipY, z, r, g, b, alpha);
            line(x, hipY, z, x, shoulderY, z, r, g, b, alpha);
            line(x, shoulderY, z, x + sin * 0.16f, y + 1.48f, z + cos * 0.16f, r, g, b, alpha);
            line(x, shoulderY, z, x - sin * 0.38f, y + 0.87f, z - cos * 0.38f, r, g, b, alpha);
            line(x, shoulderY, z, x + sin * 0.38f, y + 0.87f, z + cos * 0.38f, r, g, b, alpha);
            line(x, hipY, z, x - 0.25f, y + 0.08f, z, r, g, b, alpha);
            line(x, hipY, z, x + 0.25f, y + 0.08f, z, r, g, b, alpha);
            if (r > 0) {
                float head = 0.12f;
                line(x - head, y + 1.65f, z, x + head, y + 1.65f, z, r, g, b, alpha);
                line(x, y + 1.53f, z, x, y + 1.77f, z, r, g, b, alpha);
                line(x, shoulderY, z + 0.015f, x, hipY, z + 0.015f, 1f, 0.40f, 0.40f, 0.55f);
            } else {
                line(x - 0.12f, y + 1.63f, z, x + 0.12f, y + 1.63f, z, 0, 0, 0, 1);
                line(x, y + 1.51f, z, x, y + 1.75f, z, 0, 0, 0, 1);
            }
        }

        private void box(float x, float y, float z, float sx, float sy, float sz,
                         float r, float g, float b, float a) {
            Matrix.setIdentityM(model, 0);
            Matrix.translateM(model, 0, x, y, z);
            Matrix.scaleM(model, 0, sx, sy, sz);
            float[] mvp = new float[16];
            Matrix.multiplyMM(mvp, 0, vp, 0, model, 0);
            shape.drawBox(mvp, r, g, b, a);
        }

        private void line(float x1, float y1, float z1, float x2, float y2, float z2,
                          float r, float g, float b, float a) {
            shape.drawLine(vp, x1, y1, z1, x2, y2, z2, r, g, b, a);
        }
    }

    private static final class Game {
        final List<Enemy> enemies = new ArrayList<>();
        final List<Shard> shards = new ArrayList<>();
        final List<Item> items = new ArrayList<>();
        final Random random = new Random();
        float playerX, playerY, playerZ, playerAngle;
        boolean attack;
        int level, wave;
        float spawnTimer;

        Game() { spawnWave(); }

        void update(float dt, float moveX, float moveY, float facing) {
            playerAngle = facing;
            float speed = level == 1 ? 1.45f : level == 0 ? 2.5f : 2f;
            playerX += (float) (Math.sin(playerAngle) * moveY + Math.cos(playerAngle) * moveX) * speed * dt;
            playerZ += (float) (Math.cos(playerAngle) * moveY - Math.sin(playerAngle) * moveX) * speed * dt;
            playerX = clamp(playerX, -7.8f, 7.8f);
            playerZ = clamp(playerZ, -7.8f, 7.8f);
            playerY += ((level == 0 ? 0.28f : 0.02f) - playerY) * dt;
            for (Enemy e : enemies) {
                if (e.shattered) continue;
                float dx = playerX - e.x, dz = playerZ - e.z;
                float distance = (float) Math.sqrt(dx * dx + dz * dz);
                if (distance > 0.9f && distance < 8f) {
                    float enemySpeed = level == 1 ? 0.45f : 0.8f;
                    e.x += dx / distance * enemySpeed * dt;
                    e.z += dz / distance * enemySpeed * dt;
                    e.angle = (float) Math.atan2(dx, dz);
                }
                float towardEnemy = (float) Math.sin(playerAngle) * dx
                        + (float) Math.cos(playerAngle) * dz;
                boolean armed = false;
                for (Item item : items) armed |= item.held;
                if (attack && distance < (armed ? 2.3f : 1.7f) && towardEnemy > 0) shatter(e, dx, dz);
            }
            attack = false;
            for (Iterator<Shard> it = shards.iterator(); it.hasNext();) {
                Shard s = it.next();
                s.vy -= 3.4f * dt;
                s.x += s.vx * dt;
                s.y += s.vy * dt;
                s.z += s.vz * dt;
                s.life -= dt;
                if (s.life <= 0) it.remove();
            }
            for (Item item : items) {
                float dx = item.x - playerX, dz = item.z - playerZ;
                if (!item.held && dx * dx + dz * dz < 0.8f) item.held = true;
            }
            if (enemies.isEmpty() || allShattered()) {
                spawnTimer += dt;
                if (spawnTimer > 2.5f) {
                    spawnTimer = 0;
                    level = (level + 1) % 3;
                    wave++;
                    spawnWave();
                }
            }
        }

        private boolean allShattered() {
            for (Enemy e : enemies) if (!e.shattered) return false;
            return true;
        }

        private void shatter(Enemy e, float dx, float dz) {
            e.shattered = true;
            e.respawn = 4.5f;
            float length = Math.max(0.1f, (float) Math.sqrt(dx * dx + dz * dz));
            for (int i = 0; i < 12; i++) {
                float a = random.nextFloat() * (float) (Math.PI * 2);
                float speed = 0.5f + random.nextFloat() * 2.0f;
                shards.add(new Shard(e.x, e.y + 0.7f + random.nextFloat(), e.z,
                        (float) Math.cos(a) * speed + dx / length * 1.5f,
                        0.5f + random.nextFloat() * 2.5f,
                        (float) Math.sin(a) * speed + dz / length * 1.5f));
            }
        }

        private void spawnWave() {
            enemies.clear();
            float[][] points = {{-6, -5}, {6, -4}, {-5, 5}, {5, 5}};
            int count = Math.min(4, 2 + wave / 2);
            for (int i = 0; i < count; i++) enemies.add(new Enemy(points[i][0], 0, points[i][1]));
            items.clear();
            items.add(new Item(-2.2f, 0.12f, 1.8f, 0));
            items.add(new Item(2.4f, 0.12f, -1.5f, 1));
            shards.clear();
        }

        private static float clamp(float value, float min, float max) {
            return Math.max(min, Math.min(max, value));
        }
    }

    private static final class Enemy {
        float x, y, z, angle, respawn;
        boolean shattered;
        Enemy(float x, float y, float z) { this.x = x; this.y = y; this.z = z; }
    }

    private static final class Shard {
        float x, y, z, vx, vy, vz, life = 1.1f;
        Shard(float x, float y, float z, float vx, float vy, float vz) {
            this.x = x; this.y = y; this.z = z; this.vx = vx; this.vy = vy; this.vz = vz;
        }
    }

    private static final class Item {
        final float x, y, z;
        final int type;
        boolean held;
        Item(float x, float y, float z, int type) {
            this.x = x; this.y = y; this.z = z; this.type = type;
        }
    }

    private static final class Shape {
        private int program, position, color, mvp;
        private static final String VERTEX =
                "uniform mat4 uMvp; attribute vec3 aPosition; void main(){ gl_Position=uMvp*vec4(aPosition,1.0); }";
        private static final String FRAGMENT =
                "precision mediump float; uniform vec4 uColor; void main(){ gl_FragColor=uColor; }";
        private final float[] cube = {
                -0.5f,-0.5f,-0.5f, 0.5f,-0.5f,-0.5f, 0.5f,0.5f,-0.5f, -0.5f,0.5f,-0.5f,
                -0.5f,-0.5f,0.5f, 0.5f,-0.5f,0.5f, 0.5f,0.5f,0.5f, -0.5f,0.5f,0.5f
        };
        private final short[] indices = {
                0,1,1,2,2,3,3,0,4,5,5,6,6,7,7,4,0,4,1,5,2,6,3,7
        };

        void initialize() {
            int vs = compile(GLES20.GL_VERTEX_SHADER, VERTEX);
            int fs = compile(GLES20.GL_FRAGMENT_SHADER, FRAGMENT);
            program = GLES20.glCreateProgram();
            GLES20.glAttachShader(program, vs);
            GLES20.glAttachShader(program, fs);
            GLES20.glLinkProgram(program);
            position = GLES20.glGetAttribLocation(program, "aPosition");
            color = GLES20.glGetUniformLocation(program, "uColor");
            mvp = GLES20.glGetUniformLocation(program, "uMvp");
        }

        void drawBox(float[] matrix, float r, float g, float b, float a) {
            use(matrix, r, g, b, a);
            FloatBuffer vertices = buffer(cube);
            short[] outline = indices;
            ByteBuffer ib = ByteBuffer.allocateDirect(outline.length * 2).order(ByteOrder.nativeOrder());
            ib.asShortBuffer().put(outline).position(0);
            GLES20.glVertexAttribPointer(position, 3, GLES20.GL_FLOAT, false, 12, vertices);
            GLES20.glDrawElements(GLES20.GL_LINES, outline.length, GLES20.GL_UNSIGNED_SHORT, ib.asShortBuffer());
            GLES20.glDisableVertexAttribArray(position);
        }

        void drawLine(float[] matrix, float x1, float y1, float z1, float x2, float y2, float z2,
                      float r, float g, float b, float a) {
            use(matrix, r, g, b, a);
            FloatBuffer vertices = buffer(new float[]{x1,y1,z1,x2,y2,z2});
            GLES20.glVertexAttribPointer(position, 3, GLES20.GL_FLOAT, false, 12, vertices);
            GLES20.glDrawArrays(GLES20.GL_LINES, 0, 2);
            GLES20.glDisableVertexAttribArray(position);
        }

        private void use(float[] matrix, float r, float g, float b, float a) {
            GLES20.glUseProgram(program);
            GLES20.glUniformMatrix4fv(mvp, 1, false, matrix, 0);
            GLES20.glUniform4f(color, r, g, b, a);
            GLES20.glEnableVertexAttribArray(position);
        }

        private static FloatBuffer buffer(float[] data) {
            FloatBuffer result = ByteBuffer.allocateDirect(data.length * 4)
                    .order(ByteOrder.nativeOrder()).asFloatBuffer();
            result.put(data).position(0);
            return result;
        }

        private static int compile(int type, String source) {
            int shader = GLES20.glCreateShader(type);
            GLES20.glShaderSource(shader, source);
            GLES20.glCompileShader(shader);
            return shader;
        }
    }
}
