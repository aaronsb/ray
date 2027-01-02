#include "../src/apps/ray/physics.h"
#include "../src/apps/ray/ray_renderer.h"
#include "../src/apps/ray/splat_sweep.h"
#include "../src/apps/ray/scene_session.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QResizeEvent>
#include <QSplitter>
#include <QTemporaryDir>
#include <QTimer>
#include <QTabBar>
#include <QTextBlock>
#include <QTreeWidget>
#include <QWindow>
#include <QToolButton>
#include <clocale>
#include <cstdio>
#ifdef Q_OS_UNIX
#include <fcntl.h>
#include <unistd.h>
#endif

#define CHECK(expr)                                                                                          \
    do {                                                                                                     \
        if (!(expr)) {                                                                                       \
            fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #expr);                                     \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)

int main(int argc, char** argv) {
    QApplication app(argc, argv);
#ifdef Q_OS_UNIX
    // Exercise the same stdin notifier as --control-stdin. Split at arbitrary
    // offsets and leave another command buffered during the epoch barrier.
    {
        int fds[2];
        const int saved = dup(STDIN_FILENO);
        CHECK(pipe(fds) == 0 && dup2(fds[0], STDIN_FILENO) == STDIN_FILENO);
        if (fds[0] != STDIN_FILENO) close(fds[0]);
        CHECK(fcntl(fds[1], F_SETFL, O_NONBLOCK) == 0);
        {
            SceneSession listener(false, true, true);
            QVector<QJsonArray> received;
            listener.dispatch = [&](const QJsonArray& args) {
                received.push_back(args);
                if (args[0] == "epoch-spheres") listener.awaitEpoch(1);
                return true;
            };
            listener.ready();
            const auto send = [&](QByteArray bytes) {
                while (!bytes.isEmpty()) {
                    const int n = int(std::min<qsizetype>(bytes.size(), 2003));
                    if (write(fds[1], bytes.constData(), n) != n) return false;
                    bytes.remove(0, n);
                    app.processEvents();
                }
                return true;
            };
            const QJsonArray frame{"epoch-spheres", 1, 1, 0, 30, QString(commands::epochTokenLimit, 'A')};
            const auto bytes = QJsonDocument(frame).toJson(QJsonDocument::Compact);
            CHECK(send(bytes) && received.isEmpty());
            CHECK(send("\n[\"view-sample\"]\n") && received.size() == 1 && received[0] == frame);
            listener.epochApplied(1, {{"ok", true}});
            CHECK(received.size() == 2 && received[1] == QJsonArray{"view-sample"});
            CHECK(send(QByteArray(65537, ' ')) && send("[\"view-sample\"]\n[\"highlight\"]\n"));
            CHECK(received.size() == 3 && received.back() == QJsonArray{"highlight"});
            CHECK(send(bytes + QByteArray(257, ' ') + "\n[\"view-sample\"]\n"));
            CHECK(received.size() == 4 && received.back() == QJsonArray{"view-sample"});
        }
        close(fds[1]);
        if (saved >= 0) {
            CHECK(dup2(saved, STDIN_FILENO) == STDIN_FILENO);
            close(saved);
        } else close(STDIN_FILENO);
    }
#endif
    {
        LightField::ProbeSchedule jobs;
        jobs.init(2, 0);
        auto step = [&] { return jobs.schedule({}, {0,0,1}, 800); };
        jobs.request(0, {0,0,100}, 1);
        jobs.request(1, {0,0,4}, 1);
        for (int i=0; i<6; ++i) {
            CHECK(step() && jobs.active == 1 && jobs.face == unsigned(i));
            CHECK(!jobs.table[1].offset);
            jobs.finishFace(5);
        }
        const auto first = jobs.table[1].offset;
        CHECK(first && jobs.table[1].pose == 5);
        for (int i=0; i<6; ++i) {
            CHECK(step() && jobs.active == 0);
            jobs.finishFace(6);
        }
        CHECK(jobs.table[0].offset && jobs.table[0].offset != first && !step());
        jobs.request(0, {.05f,0,100}, 1);
        CHECK(!step()); // Less than one pixel at this distance.
        jobs.request(1, {0,0,3}, 1);
        CHECK(step() && jobs.active == 1);
        jobs.finishFace(7);
        jobs.request(1, {1,0,3}, 1);
        CHECK(step() && jobs.origin.x == 0 && jobs.table[1].offset == first);
        jobs.targets[1].diameter = 0;
        CHECK(!step() && !jobs.table[1].offset && !jobs.face);
        parametric::SceneData scene;
        CHECK(parametric::SceneLoader::loadString(R"(
            (material silver (type metal))
            (shape (sphere (at 0 0 0) (r 1)) (update-probe on) silver)
            (shape (sphere (at 2 0 0) (r 1)) (update-probe off) silver)
            (instance pot (update-probe on) silver)
        )", scene));
        CHECK(scene.probeRoots == std::vector<uint32_t>{0});
        CHECK(scene.patchInstances.at(0).updateProbe);
        parametric::SceneData bad;
        CHECK(!parametric::SceneLoader::loadString(R"(
            (material silver (type metal))
            (shape (sphere (at 0 0 0) (r 1)) (update-probe maybe) silver)
        )", bad));
    }
    // A preorder branch must skip exactly its descendants on a miss.
    // Check an uneven tree, including a rebuild with no roots.
    parametric::CSGScene solids;
    parametric::CSGBVH hierarchy;
    for (int i = 0; i < 13; ++i)
        solids.addSphereShape(float((7*i)%13), 0, 0, .25f, 0);
    hierarchy.build(solids);
    for (unsigned i = 0; i < hierarchy.nodeCount(); ++i) {
        const auto& node = hierarchy.nodes[i];
        if (node.first != UINT32_MAX) continue;
        unsigned end = i + 1;
        for (int child = 0; child < 2; ++child) {
            CHECK(end < hierarchy.nodeCount());
            const auto& next = hierarchy.nodes[end];
            end = next.first == UINT32_MAX ? next.skipOrCount : end + 1;
        }
        CHECK(end == node.skipOrCount);
    }
    CHECK(hierarchy.nodes.front().skipOrCount == hierarchy.nodeCount());
    hierarchy.build({});
    CHECK(hierarchy.empty() && hierarchy.rootIndices.empty());

    // Far out in space the shaders still see where the camera looks. They get
    // the eye and the aim as floats and take one from the other.
    for (float out : {0.f, 900.f, 7e3f, 4e5f, 2.2e7f, 4e8f})
        for (int k = 0; k < 48; ++k) {
            RayCamera far;
            const QVector3D target(out * std::cos(1.3f * k), out * std::sin(.9f * k), out * std::sin(1.3f * k));
            far.circle(target, 6.4f, .7f * k, 1.4f * std::sin(2.1f * k));
            QVector3D eye;
            far.getPosition(eye[0], eye[1], eye[2]);
            CHECK(((far.aim() - eye).normalized() - far.forward()).length() < 2e-4f);
            CHECK(out > 900 || far.aim() == target);
        }

    RayCamera camera;
    camera.circle({0, 1, 0}, 18, 0, .5f);
    camera.pan(3, -4);
    CHECK(camera.target().x() > 0 && camera.target().z() < 0 && camera.target().y() == 1);
    const auto ground = camera;
    camera.pan(3, -4, true);
    CHECK(camera.target().x() == ground.target().x() && camera.target().z() == ground.target().z() && camera.target().y() > 1);
    camera.pan(-3, 8, true);
    CHECK(camera.target().y() < 1);
    auto y = camera.target().y();
    camera.screenPan(0, 12, 600);
    CHECK(camera.target().y() > y);
    const auto start = camera;
    float eyeX, eyeY, eyeZ;
    camera.orbit(90);
    camera.getPosition(eyeX, eyeY, eyeZ);
    CHECK(std::abs(eyeZ - start.target().z()) < 1e-5 && eyeX > start.target().x());
    for (int step = 0; step < 720; ++step) {
        camera.orbit(-.5f);
        float x, y, z;
        camera.getPosition(x, y, z);
        CHECK(y == eyeY && std::abs(std::hypot(x-start.target().x(), y-start.target().y(), z-start.target().z())
                                    - start.distance()) < 1e-5);
    }
    camera.orbit(-90);
    CHECK((camera.forward() - start.forward()).length() < 1e-4);
    camera.circle({0, 1, 0}, 18, .4f, 1.54f);
    const float down = camera.forward().y();
    camera.orbit(1);
    CHECK(camera.forward().y() == down);
    {
        RayCamera view;
        view.circle({0, 1, 0}, 18, 0, 0);
        CHECK(view.sweep(0,24) == view);
        CHECK(view.sweep(1,24).forward().y() < 0 && view.sweep(1,24).distance() > view.distance());
        CHECK(QVector3D::dotProduct(view.forward(),view.sweep(12,24).forward()) < -.999f);
        SplatHit hits[16];
        for (auto& hit : hits) hit = {4,0,1,0}; // +Z
        SplatSweep sweep;
        const QSize size(4,4);
        CHECK(sweep.collect(view,size,hits,0,4,1000));
        CHECK(sweep.collect(view,size,hits,1,4,1000));
        CHECK(sweep.samples.size()==16);
        hits[0].depth=2;
        hits[1].material=1;
        hits[2].surface=3;
        CHECK(sweep.collect(view,size,hits,2,4,1000));
        CHECK(sweep.samples.size()==19);
        hits[0].packed=0x7fff7fffu;
        CHECK(hits[0].normal()==QVector3D(0,0,-1));

        // Recover a known degree-three appearance from a rotated hemisphere.
        // Each color exercises a different channel and harmonic band.
        SplatAppearance fit(16);
        const auto normal = QVector3D(1,2,3).normalized();
        for (int i=0;i<64;++i) {
            auto d = SplatSweep::direction(normal,i,64);
            float incidence = -QVector3D::dotProduct(normal,d);
            CHECK(std::abs(d.length()-1)<1e-5 && std::abs(incidence-(i+.5)/64)<1e-5);
            fit.observe(d,{.5f-.2f*d.y(),.5f+.3f*d.x()*d.y(),
                           .5f+.1f*d.z()*(5*d.z()*d.z()-3)},incidence);
        }
        float sh[48]{};
        CHECK(fit.encode(sh,16,0));
        CHECK(std::abs(sh[3]-.2/.488602512)<1e-4);
        CHECK(std::abs(sh[3+15+3]-.3/1.092548431)<1e-4);
        CHECK(std::abs(sh[3+30+11]-.1/.373176333)<1e-4);
        SplatAppearance sparse(16);
        CHECK(!sparse.encode(sh,16));
        sparse.observe(normal,{1,0,.5},1);
        CHECK(sparse.needsRefinement());
        CHECK(sparse.encode(sh,16));
        CHECK(std::abs(sh[0]*.282094792f-.5f)<1.e-5f);
        for (int i=3;i<48;++i) CHECK(std::abs(sh[i])<1.e-5f);

        // A smooth lobe needs no extra probes. Alternating bright and dark
        // paths cannot be explained by the band-limited fit.
        SplatAppearance smooth(16), checker(16), dc(1);
        for (int i=0;i<64;++i) {
            auto d = SplatSweep::direction(normal,i,64);
            float v = float(i%2);
            smooth.observe(d,{.5f+.1f*d.x(),.3f,.8f},1);
            checker.observe(d,{v,v,v},1);
            dc.observe(d,{v,v,v},1);
        }
        CHECK(!smooth.needsRefinement());
        CHECK(checker.needsRefinement());
        float constant[3]{};
        CHECK(dc.encode(constant,1));
        for (auto c : constant) CHECK(std::abs(c)<1.e-5f);
    }
    for (auto src : {"(physics off) (body a (shape sphere) (material glass))",
                     "(smooth-mesh missing)",
                     "(physics on) (smooth-mesh dragon (passes 1.5))",
                     "(physics on) (smooth-mesh dragon (passes 129))",
                     "(physics on) (smooth-mesh dragon (limit -0.1))",
                     "(physics on) (smooth-mesh dragon (unknown 1))",
                     "(physics on) (smooth-mesh dragon (passes 2) (passes 3))",
                     "(physics on) (smooth-mesh dragon) (smooth-mesh dragon)",
                     "(physics maybe)",
                     "(physics on) (physics off)",
                     "(material a (base missing))",
                     "(material a) (material a)",
                     "(materials test 2.5 (type glass))",
                     "(material a (type typo))",
                     "(physics on (bands 7.5))",
                     "(physics on (bands 14))",
                     "(material a (type glass) (dispersion -0.01))",
                     "(material a (type glass) (dispersion 0.101))",
                     "(material a (rgb (random 2 1) 0 0))",
                     "(let x (sqrt -1))",
                     "(let x (/ 1 0))",
                     "(seed 1.1)",
                     "(let v (index))",
                     "(let x (noise))",
                     "(material a (type marble) (scale 0))",
                     "(control Go (call missing)) (physics)",
                     "(control Go (pause)) (control Go (clear)) (physics)",
                     "(render (mode stable))",
                     "(render (mode quality))",
                     "(render (temporal on))",
                     "(render (history-cap 8))",
                     "(render (caustic-decay 0.7))",
                     "(render (caustic-grid adaptive))",
                     "(choice mode a)",
                     "(control Go (clear extra))",
                     "(control Go (unknown))",
                     "(var x 1.2.3 0 2)",
                     "(typo)",
                     "atom",
                     "(on start (call missing))",
                     "(action cycle (call cycle))",
                     "(emitter bad (bodies undefined))",
                     "(var x 10 0 1)",
                     "(physics (gravity 0 $missing 0))",
                     "(physics on (meters-per-unit 0))",
                     "(body invalid (shape dragon) (material glass) (scale 0))",
                     "(physics (meters-per-unit 1)) (physics (meters-per-unit 2))",
                     "(buffer b (capacity 0))",
                     "(buffer b (capacity 49))",
                     "(buffer b (capacity 1.5))",
                     "(buffer b (capacity 1)) (buffer b (capacity 2))",
                     "(body a (shape sphere) (material glass) (buffer missing))",
                     "(action a (for-each missing (impulse 0 1 0)))",
                     "(on (delay missing 1) (impulse 0 1 0))",
                     "(on (tick 0) (clear))",
                     "(on (tick 1.5) (clear))",
                     "(on (time -1) (clear))",
                     "(on (time 1) (impulse 0 1 0))",
                     "(pendulum (body missing) (chain gold))",
                     "(render (focal-length 0))",
                     "(render (focus-distance 0))",
                     "(render (aperture -1))",
                     "(render (lens-sampling invalid))",
                     "(render (lens-samples 0))",
                     "(render (lens-samples 3.5))",
                     "(render (lens-samples 9))",
                     "(render (caustic-cell-size 0))",
                     "(track x (key 0 1))",
                     "(track x (key 0 1) (key 0 2))",
                     "(track x (key 0 1) (key 2 2 3 4))",
                     "(track x (key 0 1) (key 2 2)) (materials m $x (type glass))",
                     "(camera (at 0 1 0) (target 0 0 0))",
                     "(pendulum (body bob) (chain link) (damping 1.01))",
                     "(projector (source missing))",
                     "(material a (type diffuse)) (projector (source a))",
                     "(material a (type emissive)) (projector (source a))",
                     "(projector (source a) (intensity 1))",
                     "(physics (ior 1.5))",
                     "(physics off) (material m) (floor m (collision on))",
                     "(bounds (box (min 0 0 0) (max -1 2 3)))",
                     "(bounds)",
                     "(bounds (box (at 0 0 0) (size 2 0 2)))",
                     "(bounds (box (at 0 0 0) (size 2 2 2)) (box (at 5 0 0) (half -1 1 1)))",
                     "(bounds (box (at -3 0 0) (size 2 2 2)) (box (at 3 0 0) (size 2 2 2))) "
                     "(body b (shape sphere) (material glass)) (emitter gap (bodies b) (at 0 0 0))",
                     "(physics on) (material m) (floor m (collision typo))",
                     "(physics on) (collider (box (at 0 0 0) (half 1 0 1)))",
                     "(physics on) (collider (box (at 0 0 0) (half 1 1 1)) absent)",
                     "(physics off) (collider (box (at 0 0 0) (half 1 1 1)))",
                     "(material m (family unknown))",
                     "(palette p (family unknown))",
                     "(palette p (family crystals))",
                     "(material m (family minerals)) (palette p (family minerals) (pick m))",
                     "(palette p (pick))",
                     "(palette p (pick missing))",
                     "(palette p (pick glass) (metal steel))",
                     "(palette p (glass glass) (metal missing))",
                     "(palette p (glass) (metal gold))",
                     "(material p) (palette p (glass glass) (metal gold))"}) {
        parametric::SceneData data;
        CHECK(!parametric::SceneLoader::loadString(src, data));
    }

    // Smoothing a named OBJ must leave the raw asset and its topology alone.
    // The parameter is relative to the model diameter, before instance scale.
    {
        QTemporaryDir dir;
        CHECK(dir.isValid());
        const auto root = dir.path().toStdString() + "/";
        std::ofstream(root + "shape.obj") << "v 1 1 1\nv -1 -1 1\nv 1 -1 -1\nv -1 1 -1\n"
                                             "f 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
        parametric::SceneData study;
        CHECK(parametric::SceneLoader::loadString(R"(
            (physics off)
            (smooth-mesh polished (passes 4) (limit 0.01))
            (obj-mesh polished "shape.obj")
            (obj-mesh raw "shape.obj")
            (smooth-mesh raw (passes 0))
        )", study, root));
        const auto& raw = study.objMeshes.at("raw");
        const auto& polished = study.objMeshes.at("polished");
        CHECK(raw.triangles.size() == 4 && polished.triangles.size() == 4);
        CHECK(raw.vertices.size() == 4 && polished.vertices.size() == 4);
        for (size_t i = 0; i < raw.vertices.size(); ++i) {
            const auto& v = raw.vertices[i].position;
            CHECK(std::abs(v.length() - std::sqrt(3.f)) < 1e-5f);
            float shift = (polished.vertices[i].position - v).length();
            CHECK(shift > .03f && shift <= .02f * v.length());
            CHECK(std::abs(polished.vertices[i].normal.length() - 1.f) < 1e-5f);
        }
    }
    // A spline passes through its keys without stopping, and a loop has no kink.
    {
        const parametric::SceneTrack track(parametric::parseSExp(
            "(track p (loop on) (ease spline) (key 0 0) (key 1 1) (key 3 -1) (key 4 0))")[0]);
        auto at = [&](double t) { return track.sample(t)[0]; };
        auto speed = [&](double t) { return (at(t + 1e-5) - at(t)) / 1e-5; };
        for (auto [t, v] : {std::pair{0., 0.}, {1., 1.}, {3., -1.}}) CHECK(std::abs(at(t) - v) < 1e-9);
        CHECK(std::abs(at(4 - 1e-9)) < 1e-6);
        for (double t : {1., 3.}) CHECK(std::abs(speed(t) - speed(t - 1e-5)) < 1e-3);
        CHECK(std::abs(speed(0) - speed(4 - 2e-5)) < 1e-3 && speed(0) > .5);
        // A brightness that rises from zero must not dip below it first.
        const parametric::SceneTrack glow(parametric::parseSExp(
            "(track g (ease spline) (key 0 0) (key 1 0) (key 2 90) (key 3 0) (key 4 0))")[0]);
        for (double t = 0; t < 4; t += .01) CHECK(glow.sample(t)[0] >= 0 && glow.sample(t)[0] <= 90);
        const parametric::SceneTrack behind(parametric::parseSExp("(track q (follow p 1.5))")[0], {{"p", track}});
        for (double t : {0., 1., 2.5, 9.}) CHECK(std::abs(behind.sample(t)[0] - at(t + 2.5)) < 1e-9);
    }
    // A finish shares maps across inherited roughness settings. Explicit
    // data maps never turn legacy diffuse or authored glass into a coating.
    {
        parametric::SceneData study;
        CHECK(parametric::SceneLoader::loadString(R"(
            (physics off)
            (material soil (finish dielectric) (albedo-map "soil base.png") (normal-map "n.png")
                (height-map "h.png") (relief 0.02) (roughness-map "r.png") (occlusion-map "o.png"))
            (material wet (base soil) (roughness 0.33) (tile-blend 0))
            (material other (base soil) (normal-map "other.png"))
            (floor (y 0) wet)
        )", study, "maps/"));
        const auto& lib = study.materials;
        CHECK(lib.images().size() == 2);
        const auto& maps = lib.images().front();
        CHECK(maps.color == "maps/soil base.png" && maps.normal == "maps/n.png" && maps.mask.empty());
        CHECK(maps.height == "maps/h.png" && maps.relief == .02f && maps.roughness == "maps/r.png");
        CHECK(maps.occlusion == "maps/o.png" && lib.images()[1].normal == "maps/other.png");
        const auto& wet = lib.materials().at(lib.find("wet"));
        CHECK(wet.tileBlend == 1 && wet.seed == 0 && !lib.materials().at(lib.find("soil")).tileBlend);
        CHECK(wet.baseMap == lib.materials().at(lib.find("soil")).baseMap && wet.roughness == .33f);
        for (auto bad : {"(material a (finish dielectric) (tile-blend 2.5))", "(material a (normal-map n))", "(material a (finish dielectric) (type glass))",
                         "(material a (height-map h) (finish dielectric))", "(material a (finish dielectric) (relief 1))",
                         "(material a (finish dielectric)) (shape (sphere (r 1)) a)"}) {
            parametric::SceneData invalid;
            CHECK(!parametric::SceneLoader::loadString(bad, invalid));
        }
    }
    // Material libraries name images with options, spaces and either slash.
    {
        using parametric::Mesh;
        CHECK(Mesh::mapFile("  -s 2 2 1 -clamp on -o .5 my stone.png \r") == "my stone.png");
        CHECK(Mesh::mapFile("maps\\old\\wall 2.png") == "maps/old/wall 2.png");
        CHECK(Mesh::mapFile("-s 1 2.png") == "2.png" && Mesh::mapFile("-dash.png") == "-dash.png");
        CHECK(Mesh::mapFile(" -s 1 1 1 7") == "7" && Mesh::mapFile("  ").empty());
        QTemporaryDir dir;
        CHECK(dir.isValid());
        const auto root = dir.path().toStdString() + "/";
        std::ofstream(root + "wall.mtl") << "newmtl stone\nKd 0.5 0.6 0.7\nmap_Kd -s 1 1 1 maps\\my stone.png\n"
                                            "newmtl plain\nKd 0.1 0.2 0.3\n"
                                            "newmtl trim\nmap_Kd maps/my stone.png\n"
                                            "newmtl lamp\nKe 2 2 2\nmap_Kd lamp.png\n"
                                            "newmtl leaf\nmap_Kd maps/my stone.png\nmap_d -imfchan m maps/leaf shape.png\n";
        std::ofstream(root + "wall.obj") << "mtllib wall.mtl\nv 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\n"
                                            "vt 0 0\nvt 3 0\nvt 3 -2\n"
                                            "usemtl stone\nf 1/1 2/2 3/3\nusemtl plain\nf 1 3 4\n"
                                            "usemtl trim\nf 1/1 3/3 4/2\nusemtl lamp\nf 1/1 2/2 4/3\n";
        parametric::SceneData study;
        CHECK(parametric::SceneLoader::loadString(R"(
            (physics off)
            (obj-mesh wall "wall.obj")
            (instance wall (at 0 0 0) file-materials)
        )", study, root));
        const auto& images = study.materials.images();
        CHECK(images.size() == 2 && images[0].color == root + "maps/my stone.png" && images[0].mask.empty());
        auto map = [&](const char* name) { return study.materials.materials()[study.materials.find(name)].baseMap; };
        CHECK(map("wall/stone") == 1 && map("wall/trim") == 1);
        CHECK(map("wall/plain") == 0 && map("wall/lamp") == 0);
        CHECK(map("wall/leaf") == 2 && images[1].color == images[0].color &&
              images[1].mask == root + "maps/leaf shape.png");
        CHECK(study.materials.hasMask(study.materials.find("wall/leaf")) &&
              !study.materials.hasMask(study.materials.find("wall/stone")));
        // Names may contain spaces, and indices may count back.
        std::ofstream(root + "two bricks.mtl") << "newmtl brick red\r\nKd 1 0 0\r\nnewmtl brick blue\r\nKd 0 0 1\r\n";
        std::ofstream(root + "bricks.obj") << "mtllib two bricks.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\n"
                                              "usemtl brick red\nf 1 2 3\nusemtl brick blue\nf -4 -2 -1\n";
        const auto bricks = Mesh::loadOBJ(root + "bricks.obj");
        CHECK(bricks.missingLibraries.empty() && bricks.fileMaterials.size() == 2 && bricks.triangles.size() == 2);
        CHECK(bricks.fileMaterials[bricks.triangles[0].materialId].diffuse.x == 1);
        CHECK(bricks.fileMaterials[bricks.triangles[1].materialId].diffuse.z == 1);
        CHECK(bricks.vertices[bricks.triangles[1].v0].position.x == 0 &&
              bricks.vertices[bricks.triangles[1].v2].position.z == 1);
        std::ofstream(root + "lost.obj") << "mtllib gone.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl a\nf 1 2 3\n";
        CHECK(Mesh::loadOBJ(root + "lost.obj").missingLibraries == std::vector<std::string>{root + "gone.mtl"});
        for (const char* face : {"0 1 2", "1 2 4", "-4 1 2"}) {
            std::ofstream(root + "bad.obj") << "v 0 0 0\nv 1 0 0\nv 0 1 0\nf " << face << "\n";
            bool rejected = false;
            try { Mesh::loadOBJ(root + "bad.obj"); } catch (const std::exception&) { rejected = true; }
            CHECK(rejected);
        }
        // Two faces at a right angle keep their own normals. Normals in the
        // file win over the crease.
        const std::string corner90 = "v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\n";
        std::ofstream(root + "corner.obj") << corner90 << "f 1 2 3\nf 1 4 2\n";
        std::ofstream(root + "smooth.obj") << corner90 << "vn 0 0.6 0.8\nf 1//1 2//1 3//1\nf 1//1 4//1 2//1\n";
        auto creased = Mesh::loadOBJ(root + "corner.obj"), authored = Mesh::loadOBJ(root + "smooth.obj");
        creased.computeCreaseNormals(40);
        authored.computeCreaseNormals(40);
        CHECK(creased.vertices[creased.triangles[0].v0].normal.z == 1 &&
              creased.vertices[creased.triangles[1].v0].normal.y == 1);
        for (const auto& v : authored.vertices) CHECK(v.normal.y == .6f && v.normal.z == .8f);
        // Splitting vertices at creases keeps their coordinates.
        const auto& wall = study.objMeshes.at("wall");
        const auto& corner = wall.vertices[wall.triangles[0].v2];
        CHECK(corner.u == 3 && corner.v == -2);
    }
    const auto tree = parametric::parseSExp(R"(
        (physics off)
        (var seed 18 0 50)
        (seed $seed)
        (let x (sin (/ (pi) 2)))
        (material parent (type metal) (roughness 0.25))
        (materials swatch 4 (base parent)
            (rgb (random 0.2 0.7) (* $x (/ (index) 4)) (noise -1.5 0.2)))
        (shape (sphere (at 0 1 0) (r (+ 0.5 (fbm 0.1)))) swatch-4)
    )");
    parametric::SceneData a, b, c;
    c.overrides["seed"] = 19;
    for (auto* d : {&a, &b, &c})
        CHECK(parametric::SceneLoader::verify(tree, *d));
    CHECK(!a.physics.active() && a.materials.count() == 5);
    const auto& mats = a.materials.materials();
    CHECK(mats[1].r != mats[2].r && mats[1].b == mats[2].b);
    CHECK(mats[4].g == .75f && mats[4].roughness == .25f && mats[4].type == 1);
    CHECK(mats[3].r == b.materials.materials()[3].r && mats[3].r != c.materials.materials()[3].r);
    parametric::SceneData glass;
    CHECK(parametric::SceneLoader::loadString(R"(
        (physics off)
        (material plain (type glass) (ior 1.5))
        (material split (base plain) (dispersion 0.04))
        (materials cut 2 (base split))
        (material clear (base split) (dispersion 0))
    )", glass));
    const auto& variants = glass.materials.materials();
    CHECK(variants.size() == 5 && variants[0].dispersion == .012f);
    CHECK(variants[2].dispersion == .04f && variants[3].dispersion == .04f && variants[4].dispersion == 0);
    parametric::SceneData spectrum;
    CHECK(parametric::SceneLoader::loadFile("scenes/optics/gem-spectrum.scene", spectrum));
    CHECK(spectrum.physics.dispersion < 0 && spectrum.physics.bands == 13);
    parametric::SceneData eight;
    eight.overrides["bands"] = 1;
    CHECK(parametric::SceneLoader::loadFile("scenes/optics/gem-spectrum.scene", eight));
    CHECK(eight.physics.bands == 8);
    for (const auto* name : {"diamond", "pink-spinel", "aquamarine"})
        CHECK(spectrum.materials.materials().at(spectrum.materials.find(name)).dispersion == .05f);
    parametric::SceneData invalid;
    CHECK(!parametric::SceneLoader::lint(parametric::parseSExp("(choice m meshes typo) (render (lens-sampling $m))"),
                                         invalid));
    parametric::SceneData indoor, outdoor, alternate;
    CHECK(parametric::SceneLoader::loadFile("scenes/physics/gumballs.scene", indoor));
    CHECK(parametric::SceneLoader::loadFile("scenes/physics/gumballs-outdoors.scene", outdoor));
    CHECK(outdoor.floor.enabled && outdoor.floor.y == -2 && !indoor.floor.enabled);
    CHECK(indoor.physics.bounds && !outdoor.physics.bounds && outdoor.physics.floorY == -2);
    PhysicsWorld openAir(outdoor.physics);
    openAir.advance(.05);
    CHECK(openAir.move(0, 5, 4, -6) && !openAir.move(0, 4, -3, 0));
    CHECK(openAir.impulse(0, 3, 0, 0));
    openAir.advance(.1);
    CHECK(openAir.instances()[0].transform.px > 5);
    {
        parametric::SceneData rooms;
        CHECK(parametric::SceneLoader::loadString(R"(
            (physics on (gravity 0 0 0))
            (let width 4)
            (bounds (box (at -2 0 0) (size $width 4 4))
                    (box (at 2 0 0) (size (+ 2 2) 2 2)))
            (bounds (box (min 6 -1 -1) (max 8 1 1)))
            (body b (shape sphere) (material glass) (restitution 0))
            (emitter launch (bodies b) (at -1 0 0) (velocity 4 0 0))
            (on start (emit launch))
        )", rooms));
        CHECK(rooms.physics.regions.size() == 3 && rooms.physics.upper(0) == 8);
        PhysicsWorld tunnel(rooms.physics);
        for (int i=0; i<6; ++i) tunnel.advance(.1);
        CHECK(tunnel.instances().at(0).transform.px > .5f); // crosses the opening
        CHECK(tunnel.move(0,0,0,0)); // footprint spans both boxes
        CHECK(!tunnel.move(0,.1f,.85f,0)); // footprint intersects the upper step
        CHECK(!tunnel.move(0,5,0,0));
        CHECK(tunnel.move(0,7,0,0));
        CHECK(tunnel.impulse(0,-12,0,0));
        for (int i=0; i<12; ++i) tunnel.advance(.1);
        CHECK(tunnel.instances().at(0).transform.px >= 6.30f);
    }
    {
        // No mesh, bounding box or floor. Only a sparse set of supported
        // cells should stop the falling body. Cold pages rebuild on demand.
        parametric::SceneData data;
        CHECK(parametric::SceneLoader::loadString(R"(
            (physics on)
            (body b (shape sphere) (material glass) (restitution 0))
            (emitter drop (bodies b) (at 1 3 1))
            (emitter extra (bodies b) (at 9 2 1) (count 3) (interval 0.1))
            (on start (emit drop))
        )", data));
        PhysicsWorld world(data.physics);
        for (int tile=0; tile<160; ++tile) {
            for (int x=0; x<8; ++x)
                for (int z=0; z<8; ++z) {
                    float p[]{tile*4.f+.125f+x*.25f,0,.125f+z*.25f,.8f};
                    world.sampleSplat(p,1);
                    world.sampleSplat(p,1);
                }
        }
        world.finishSplats();
        CHECK(world.surfaceStats().warmTiles == 0);
        world.advance(.1);
        CHECK(world.surfaceStats().generatedFaces == 0);
        for (int i=0; i<16; ++i) world.advance(.1);
        CHECK(std::abs(world.instances()[0].transform.py-.33f)<.02f);
        auto stats = world.surfaceStats();
        CHECK(stats.generatedFaces && stats.warmTiles == 1 && stats.byteLimit <= 16*1024*1024);
        CHECK(world.command("emit","extra"));
        for (int i=0; i<12; ++i) world.advance(.1);
        CHECK(world.instances().size()==4);
        for (int tile=0; tile<160; tile+=4) {
            for (int i=0; i<4; ++i)
                CHECK(world.move(i,(tile+i)*4.f+1,.34f,1));
            world.advance(.009);
        }
        stats = world.surfaceStats();
        CHECK(stats.warmTiles <= stats.capacity && stats.evictions);
        CHECK(world.move(0,1,.4f,1));
        for (int i=0; i<8; ++i) world.advance(.1);
        CHECK(world.surfaceStats().generatedFaces > stats.generatedFaces);
        CHECK(std::abs(world.instances()[0].transform.py-.33f)<.02f);
        const auto faces = world.contactTriangles();
        CHECK(faces.size() == 9 * world.surfaceStats().fineFaces);
        bool rebuilt = false;
        for (size_t i=0; i<faces.size(); i+=3)
            if (faces[i] < 2 && faces[i+1] == 0) rebuilt = true;
        CHECK(rebuilt);
        CHECK(world.command("clear") && world.surfaceStats().warmTiles == 0);
        CHECK(world.contactTriangles().empty());
    }
    {
        parametric::SceneData boxTest;
        CHECK(parametric::SceneLoader::loadString(R"(
            (physics on)
            (collider (box (min (- 0 1) -1 -1) (max 1 1 1)))
            (collider (box (at 0 0 0) (size 2 2 2)))
        )", boxTest));
        CHECK(boxTest.physics.colliders[0].half == boxTest.physics.colliders[1].half);
        parametric::SceneData conflict;
        CHECK(!parametric::SceneLoader::loadString(R"(
            (viewpoint close (at 0 1 2) (target 0 0 0) (focal-length 35) (key x))
            (viewpoint far (at 0 1 8) (target 0 0 0) (focal-length 20) (key x))
        )", conflict));
    }
    parametric::SceneData shifted;
    CHECK(parametric::SceneLoader::loadString(R"(
        (physics on)
        (material ground)
        (floor (y -4) ground (collision on))
        (body ball (shape sphere) (material glass))
        (body large (shape sphere) (material glass) (scale 2))
        (emitter drop (bodies ball) (at 4 1 6))
        (emitter second (bodies large) (at 7 1 6))
        (on start (emit drop) (emit second))
    )", shifted));
    PhysicsWorld landing(shifted.physics);
    for (int i = 0; i < 40; ++i) landing.advance(.1);
    CHECK(std::abs(landing.instances()[0].transform.py + 3.67f) < .02f);
    CHECK(landing.instances().size() == 2 && landing.meshes().size() == 1);
    CHECK(landing.instances()[1].transform.scale == 2.f);
    CHECK(std::abs(landing.instances()[1].transform.py + 3.34f) < .02f);
    parametric::SceneData slats;
    CHECK(parametric::SceneLoader::loadString(R"(
        (physics on)
        (material wood)
        (collider (box (at -1 0 0) (half 0.5 0.1 1)) wood)
        (collider (box (at 1 0 0) (half 0.5 0.1 1)))
        (body ball (shape sphere) (material glass))
        (emitter board (bodies ball) (at -1 1 0))
        (emitter gap (bodies ball) (at 0 1 0))
        (on start (emit board) (emit gap))
    )", slats));
    CHECK(slats.csg.rootCount() == 0 && slats.csg.primitiveCount() == 1);
    CHECK(slats.physics.photonMaterials.at(0) == slats.materials.find("wood"));
    PhysicsWorld bench(slats.physics);
    for (int i = 0; i < 12; ++i) bench.advance(.1);
    CHECK(bench.instances().size() == 2);
    CHECK(std::abs(bench.instances()[0].transform.py - .43f) < .02f);
    CHECK(bench.instances()[1].transform.py < -1);
    {
        QTemporaryDir dir;
        CHECK(dir.isValid());
        const auto root = dir.path().toStdString();
        auto platform = [&](uint32_t last) {
            std::ofstream file(root + "/test.rsm", std::ios::binary);
            uint32_t header[]{0x314d5352, 4, 2};
            float points[]{-1,0,-1, 1,0,-1, 1,0,1, -1,0,1};
            uint32_t triangles[]{0,2,1, 0,3,last};
            file.write(reinterpret_cast<char*>(header), sizeof(header));
            file.write(reinterpret_cast<char*>(points), sizeof(points));
            file.write(reinterpret_cast<char*>(triangles), sizeof(triangles));
        };
        platform(2);
        parametric::SceneData surface;
        CHECK(parametric::SceneLoader::loadString(R"(
            (physics on)
            (collider (surface "test.rsm") (photons on))
            (body ball (shape sphere) (material glass) (update-probe on))
            (emitter platform (bodies ball) (at 0 1 0))
            (emitter edge (bodies ball) (at 2 1 0))
            (on start (emit platform) (emit edge))
        )", surface, root));
        CHECK(surface.physics.surface && surface.physics.surface->triangles.size() == 2);
        CHECK(surface.physics.surfacePhotons && surface.physics.colliders.empty());
        CHECK(surface.csg.rootCount() == 0);
        PhysicsWorld ground(surface.physics);
        CHECK(ground.surfaceStats().warmTiles == 0 && ground.surfaceStats().totalFaces == 2);
        for (int i = 0; i < 20; ++i) ground.advance(.1);
        CHECK(ground.instances().size() == 2);
        CHECK(ground.instances()[0].updateProbe && ground.instances()[1].updateProbe);
        CHECK(std::abs(ground.instances()[0].transform.py - .33f) < .02f);
        CHECK(ground.instances()[1].transform.py < -1);
        CHECK(ground.surfaceStats().fineFaces == 2);
        for (int i = 0; i < 30; ++i) ground.advance(.1);
        CHECK(ground.surfaceStats().fineFaces == 2); // sleeping support
        CHECK(ground.move(0, 25, 5, 0));
        for (int i = 0; i < 10; ++i) ground.advance(.1);
        CHECK(ground.surfaceStats().warmTiles == 0 && ground.surfaceStats().fineFaces == 0);
        CHECK(ground.command("restart"));
        ground.advance(.01);
        CHECK(ground.move(0, 0, 5, 0));
        CHECK(ground.impulse(0, 0, -23, 0));
        ground.advance(.01);
        CHECK(ground.surfaceStats().warmTiles > 0 && ground.surfaceStats().fineFaces == 0);
        ground.advance(.1);
        ground.advance(.05);
        CHECK(ground.surfaceStats().fineFaces == 2);
        ground.advance(.1);
        CHECK(ground.instances()[0].transform.py > 0);
        CHECK(ground.command("clear"));
        CHECK(ground.surfaceStats().warmTiles == 0);

        const auto resource = R"((physics on) (splat-set "set.ply" (at 1 2 3) (scale 2)
            (cache "set.rsc") (fallback (box (at 0 0 0) (half 1 1 1)))))";
        parametric::SceneData absent;
        CHECK(parametric::SceneLoader::loadString(resource, absent, root));
        CHECK(absent.splats && !absent.splats->count && absent.physics.colliders.size() == 1);
        {
            std::ofstream file(root + "/set.ply", std::ios::binary);
            file << "ply\nformat binary_little_endian 1.0\nelement vertex 1\n";
            file << "comment ray_camera_v1 0 1 4 0 1 0 42\n";
            for (auto k : {"x","y","z","nx","ny","nz","f_dc_0","f_dc_1","f_dc_2","opacity",
                           "scale_0","scale_1","scale_2","rot_0","rot_1","rot_2","rot_3"})
                file << "property float " << k << "\n";
            file << "end_header\n";
            float sample[17]{};
            sample[13]=1;
            file.write(reinterpret_cast<char*>(sample), sizeof(sample));
        }
        parametric::SceneData uncached;
        CHECK(parametric::SceneLoader::loadString(resource, uncached, root));
        CHECK(uncached.physics.colliders.empty() && uncached.splats->count == 1);
        CHECK(uncached.camera && uncached.camera->eye == PhysicsWorld::Vec({1,4,11}));
        CHECK(uncached.camera->target == PhysicsWorld::Vec({1,4,3}) && uncached.render.focalLength == 42);
        parametric::SceneData explicitView;
        CHECK(parametric::SceneLoader::loadString(R"(
            (splat-set "set.ply") (camera (at 0 2 7) (target 0 0 0)) (render (focal-length 50))
        )", explicitView, root));
        CHECK(explicitView.camera->eye[2] == 7 && explicitView.render.focalLength == 50);
        parametric::SceneData visual;
        CHECK(parametric::SceneLoader::loadString(R"((splat-set "set.ply"))", visual, root));
        CHECK(visual.splats->count == 1 && !visual.physics.active() && visual.splats->stride() == 68);
        {
            std::ofstream file(root + "/set.rsc", std::ios::binary);
            uint32_t header[11]{0x31435352,1,1};
            file.write(reinterpret_cast<char*>(header),sizeof(header));
            file << std::ifstream(root + "/test.rsm",std::ios::binary).rdbuf();
        }
        parametric::SceneData linked;
        CHECK(parametric::SceneLoader::loadString(resource,linked,root));
        CHECK(linked.splats->surface && linked.physics.surface == linked.splats->surface);
        CHECK(linked.physics.colliders.empty() && linked.splats->at.y == 2 && linked.splats->scale == 2);
        std::ofstream(root + "/set.ply", std::ios::binary) << "ply\n";
        parametric::SceneData invalid;
        CHECK(!parametric::SceneLoader::loadString(resource,invalid,root));
        parametric::SceneData bad;
        CHECK(!parametric::SceneLoader::loadString(R"((physics off) (collider (surface "test.rsm")))", bad, root));
        platform(4);
        CHECK(!parametric::SceneLoader::loadString(R"((physics on) (collider (surface "test.rsm")))", bad, root));
    }
    CHECK(!indoor.variables.count("ior"));
    auto ior = [&](const char* name) {
        return indoor.materials.materials().at(indoor.materials.find(name)).ior;
    };
    CHECK(ior("glass") == 1.46f && ior("tint-1") != ior("tint-2"));
    auto batch = [](PhysicsWorld& world) {
        for (int i = 0; i < 60; ++i)
            world.advance(.1);
        std::vector<std::string> names;
        for (const auto& body : world.instances())
            names.push_back(body.material);
        return names;
    };
    auto opening = [&](const auto& scene) {
        PhysicsWorld world(scene.physics);
        return batch(world);
    };
    PhysicsWorld dispenser(indoor.physics);
    CHECK(indoor.physics.smoothing.at("dragon").passes == 32);
    CHECK(outdoor.physics.smoothing.at("dragon").passes == 32);
    const auto first = batch(dispenser);
    CHECK(first.size() == 8 && first == opening(outdoor));
    CHECK(dispenser.instances().at(7).shape == "teapot");
    const auto& granite = indoor.materials.materials().at(indoor.materials.find("granite"));
    CHECK(granite.type == uint32_t(parametric::MaterialType::Granite) && granite.frequency == 17);
    const auto& shapes = indoor.variables.at("shape").options;
    auto pot = std::find_if(shapes.begin(), shapes.end(), [](const auto& option) {
        return option.asSymbol() == "teapot";
    });
    CHECK(pot != shapes.end());
    for (const char* path : {"scenes/physics/gumballs.scene", "scenes/physics/gumballs-outdoors.scene"}) {
        parametric::SceneData selected;
        selected.overrides["shape"] = double(pot - shapes.begin());
        CHECK(parametric::SceneLoader::loadFile(path, selected));
        PhysicsWorld pots(selected.physics);
        pots.advance(.1);
        CHECK(pots.instances().at(0).shape == "teapot");
        const auto& mesh = pots.meshes().at("teapot");
        double alignment = 0;
        for (const auto& t : mesh.triangles) {
            const auto& a = mesh.vertices[t.v0];
            const auto& b = mesh.vertices[t.v1];
            const auto& c = mesh.vertices[t.v2];
            const auto face = parametric::cross(b.position-a.position, c.position-a.position).normalized();
            const auto n = (a.normal + b.normal + c.normal).normalized();
            alignment += face.x*n.x + face.y*n.y + face.z*n.z;
        }
        CHECK(alignment > .95 * mesh.triangles.size());
    }
    CHECK(std::set<std::string>(first.begin(), first.end()).size() > 2);
    const auto& pool = indoor.physics.palettes.at("random");
    for (size_t i = 0; i < first.size(); ++i) {
        const auto& group = i % 4 ? pool.metal : pool.glass;
        CHECK(std::find(group.begin(), group.end(), first[i]) != group.end());
    }
    CHECK(dispenser.command("restart"));
    dispenser.advance(.01);
    CHECK(!dispenser.command("spawn", "selected"));
    CHECK(batch(dispenser) == first);
    alternate.overrides = {{"seed", 18}};
    CHECK(parametric::SceneLoader::loadFile("scenes/physics/gumballs.scene", alternate));
    CHECK(opening(alternate) != first);
    const auto& families = indoor.physics.palettes;
    CHECK(families.at("crystals").pick.size() == 9);
    CHECK(families.at("metals").pick.size() == 12);
    CHECK(families.at("amorphous").pick.size() == 9);
    CHECK(families.at("minerals").pick.size() == 4);
    CHECK(families.at("vegetation").pick == std::vector<std::string>({"walnut", "oak", "maple"}));
    CHECK(indoor.materials.family(indoor.materials.find("fire-opal")) == parametric::MaterialFamily::Amorphous);
    const auto& choices = indoor.variables.at("material").options;
    auto gemChoice = std::find_if(choices.begin(), choices.end(), [](const auto& option) {
        return option.asSymbol() == "gems";
    });
    CHECK(gemChoice != choices.end());
    parametric::SceneData gems, daylight;
    gems.overrides = {{"material", double(gemChoice - choices.begin())}, {"metal-percent", 100}};
    daylight.overrides = gems.overrides;
    daylight.overrides["metal-percent"] = 0;
    CHECK(parametric::SceneLoader::loadFile("scenes/physics/gumballs.scene", gems));
    CHECK(parametric::SceneLoader::loadFile("scenes/physics/gumballs-outdoors.scene", daylight));
    auto gemBatch = opening(gems);
    CHECK(gemBatch.size() == 8 && gemBatch == opening(daylight));
    CHECK(std::set<std::string>(gemBatch.begin(), gemBatch.end()).size() > 2);
    const auto& names = gems.physics.palettes.at("gems").pick;
    for (const auto& name : gemBatch)
        CHECK(std::find(names.begin(), names.end(), name) != names.end());
    CHECK(ior("diamond") > ior("ruby") && ior("ruby") > ior("emerald"));

    parametric::SceneData display, optics;
    CHECK(parametric::SceneLoader::loadFile("scenes/physics/gem-drop.scene", display));
    CHECK(opening(display).size() == 10);
    parametric::SceneData dragonDrop;
    CHECK(parametric::SceneLoader::loadFile("scenes/physics/dragon-drop.scene", dragonDrop));
    CHECK(dragonDrop.physics.intensity == display.physics.intensity);
    CHECK(dragonDrop.physics.view == display.physics.view && dragonDrop.physics.emitters.size() == 1);
    PhysicsWorld dragonCase(dragonDrop.physics);
    const auto& casting = dispenser.meshes().at("dragon").vertices;
    auto sameDragon = [&](const PhysicsWorld& scene) {
        const auto& other = scene.meshes().at("dragon").vertices;
        if (other.size() != casting.size()) return false;
        for (size_t i = 0; i < casting.size(); ++i)
            if ((casting[i].position - other[i].position).length() > 1e-6f) return false;
        return true;
    };
    CHECK(sameDragon(openAir) && sameDragon(dragonCase));
    {
        auto raw = indoor.physics;
        raw.smoothing.clear();
        CHECK(!sameDragon(PhysicsWorld(raw)));
    }
    dragonCase.advance(.1);
    CHECK(dragonCase.instances().size() == 1 && dragonCase.instances()[0].shape == "dragon");
    CHECK(dragonCase.key("space"));
    dragonCase.advance(.1);
    CHECK(dragonCase.instances().size() == 1 && dragonCase.instances()[0].material == "amber");
    CHECK(display.physics.gravity[1] == -9.81 && display.physics.metersPerUnit == .025);
    CHECK(indoor.physics.metersPerUnit == .04 && outdoor.physics.metersPerUnit == .04);
    parametric::SceneData lab;
    CHECK(parametric::SceneLoader::loadFile("scenes/materials/pattern-lab.scene", lab));
    CHECK(lab.physics.metersPerUnit == .1);
    PhysicsWorld candy(indoor.physics);
    candy.advance(.1);
    CHECK(std::abs((1.55 - candy.instances().at(0).transform.py) * .04 - .04905) < .001);
    PhysicsWorld falling(display.physics);
    falling.advance(.1);
    auto stones = falling.instances();
    CHECK(stones.size() == 1);
    // After 100 ms the first gem should have fallen about 4.9 cm.
    CHECK(std::abs((1.55 - stones[0].transform.py) * .025 - .04905) < .001);
    falling.advance(.05);
    CHECK(falling.instances()[0].transform.py < -1.0);
    for (int i = 0; i < 3; ++i) falling.advance(.1);
    CHECK(falling.instances().size() == 1);
    falling.advance(.01);
    CHECK(falling.instances().size() == 2);
    CHECK(display.render.causticCellSize == .025f && indoor.render.causticCellSize == .08f);
    CHECK(display.render.causticGrid == 512 && std::abs(display.physics.intensity - 12) < 1e-4);
    optics.overrides = {{"lens-samples", 1}, {"aperture", .2}};
    CHECK(parametric::SceneLoader::loadFile("scenes/optics/ior-scale.scene", optics));
    CHECK(optics.render.lensSamples == 8 && optics.render.lensSampling == parametric::LensSampling::Objects);
    CHECK(optics.materials.materials().at(optics.materials.find("lens-10")).ior == 2.4f);

    parametric::SceneData animation;
    CHECK(parametric::SceneLoader::loadFile("scenes/materials/tracks.scene", animation));
    auto mid = parametric::SceneLoader::sample(animation, 5);
    CHECK(mid.camera && mid.camera->eye[0] == 2.8 && mid.camera->target[0] == .3);
    CHECK(mid.csg.primitives()[0].x == 1 && mid.csg.transforms()[0].scale == 1.2f);
    CHECK(mid.csg.transforms()[0].rotY > 3.14 && mid.materials.materials()[0].offsetX == 1.8f);
    CHECK(mid.render.focusDistance == 5.4f);
    CHECK(animation.tracks.at("slide").sample(12.5)[0] == 0);
    CHECK(animation.tracks.at("slide").sample(10)[0] == -1);
    parametric::SceneData once;
    CHECK(parametric::SceneLoader::loadString(
        "(track r (key 0 1) (key 2 3)) (material red) (shape (sphere (r $r)) red)", once));
    CHECK(once.playing(1) && !once.playing(2));
    CHECK(!once.epochSeconds);
    {
        using namespace parametric;
        for (const auto& [text, seconds] : {std::pair{"0", 0.}, {"-1000000000000", -1.e12},
                                            {"1000000000000", 1.e12}, {"-42.125", -42.125}}) {
            SceneData fixed;
            CHECK(SceneLoader::loadString(std::string("(epoch ") + text + ") "
                "(track r (key 0 1) (key 2 3)) (material red) (shape (sphere (r $r)) red)", fixed));
            CHECK(fixed.epochSeconds == seconds);
            const auto later = SceneLoader::sample(fixed,5.);
            CHECK(later.epochSeconds == fixed.epochSeconds && later.csg.primitives()[0].param0 == 3);
        }
        for (const auto bad : {"(epoch)", "(epoch 1 2)", "(epoch nan)", "(epoch inf)", "(epoch 1000000000001)",
                               "(epoch -1000000000001)", "(epoch 0) (epoch 1)", "(track t (key 0 1) (key 1 2)) (epoch $t)"}) {
            SceneData rejected;
            CHECK(!SceneLoader::loadString(bad,rejected));
        }
    }
    CHECK(parametric::SceneLoader::sample(once, 5).csg.primitives()[0].param0 == 3);

    // Instances that stand still are left out of the frames of a track, but
    // not when one of them moves or draws random numbers.
    QTemporaryDir garden;
    const auto leaf = garden.path().toStdString() + "/leaf.obj";
    std::ofstream(leaf) << "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
    const std::string plants = "(track r (key 0 1) (key 2 3)) (material red) (shape (sphere (r $r)) red) (obj-mesh q \"" + leaf + "\")";
    for (const auto& [more, live] : {std::pair{"(instance q (at 1 2 3) red)", 0}, {"(instance q (at (random 0 1) 2 3) red)", 1},
                                     {"(instance q (at 1 2 3) red) (instance q (at $r 2 3) red)", 2}}) {
        parametric::SceneData scene;
        CHECK(parametric::SceneLoader::loadString(plants + more, scene));
        const auto frame = parametric::SceneLoader::sample(scene, 1);
        CHECK(int(frame.patchInstances.size()) == live && frame.csg.primitives()[0].param0 == 2);
    }

    // A land refuses what it cannot be combined with, before anything is made.
    {
        std::ofstream(garden.path().toStdString() + "/covers.mtl") << "newmtl soil\nKd .1 .1 .1\n";
        std::ofstream(garden.path().toStdString() + "/covers.obj") << "mtllib covers.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl soil\nf 1 2 3\n";
        const std::string base = "(obj-mesh covers \"" + garden.path().toStdString() + "/covers.obj\") (land (seed 3))", still = " (render (caustics off))";
        auto loads = [](const std::string& text) {
            parametric::SceneData scene;
            return parametric::SceneLoader::loadString(text, scene) && scene.land == 3;
        };
        CHECK(loads(base + still));
        // Only a visible ground needs the cover palette. A vacuum can still have ground.
        CHECK(loads("(planet (seed 3) (ground off))" + still));
        CHECK(!loads("(planet (seed 3) (air 0))" + still));
        CHECK(loads("(planet (seed 3) (ground off)) (material red) (obj-mesh q \"" + leaf + "\") (instance q (at 1 2 3) red)" + still));
        parametric::SceneData ball;
        const std::string around = "(obj-mesh covers \"" + garden.path().toStdString() + "/covers.obj\") (planet (seed 3))";
        CHECK(parametric::SceneLoader::loadString(around + still, ball) && ball.land == 3 && ball.planet);
        CHECK(!parametric::SceneLoader::loadString(around + still + " (land (seed 3))", ball));
        // What a scene can say of a planet, and what it hears about mistakes.
        CHECK(ball.planetSpec.name() == "3" && ball.planetSpec.landforms == "noise" && ball.planetSpec.values.empty() && ball.planetSpec.sea == 0);
        const std::string covers = "(obj-mesh covers \"" + garden.path().toStdString() + "/covers.obj\")\n";
        const auto described = [&](const std::string& planet, std::string* why) {
            parametric::SceneData scene;
            why->clear();
            return parametric::SceneLoader::loadString(covers + planet, scene, "", why) && scene.planet && scene.land == scene.planetSpec.seed ? scene.planetSpec : parametric::PlanetSpec{-1, "", {}, -1};
        };
        std::string why;
        const std::string fairSky = "(include \"scenes/planet/fair-sky.inc\")";
        auto fair = described("(planet (seed 5)) " + fairSky, &why);
        CHECK(fair.cloudField && !fair.weatherGrid && fair.cloudField->rows.size() == 1);
        CHECK(fair.cloudField->revision == "atmos/sounding-v1/fair");
        for (const auto& overrideSky : {"(cover 0)", "(weather fair)", "(air 0)"}) {
            CHECK(described("(planet (seed 5)) " + fairSky + " (planet " + overrideSky + ")", &why).seed < 0);
            CHECK(why.find("cloud-field needs air") != std::string::npos);
        }
        const std::string tile = "(material tile (finish dielectric) (albedo-map granite.ppm)) ";
        CHECK(described(tile + "(planet (seed 5) (ground-finish tile))", &why).groundFinish.has_value());
        CHECK(!described("(planet (seed 5))", &why).groundFinish.has_value());
        for (auto bad : {"(material tile) (planet (seed 5) (ground-finish tile))",
                         "(planet (seed 5) (ground-finish missing))",
                         "(material tile (finish dielectric)) (planet (seed 5) (ground off) (ground-finish tile))",
                         "(material tile (finish dielectric) (scale 2)) (planet (seed 5) (ground-finish tile))"})
            CHECK(described(bad, &why).seed == -1 && !why.empty());
        auto spec = described("(planet (seed 5) (landforms plates))", &why);
        CHECK(spec.seed == 5 && spec.landforms == "plates" && spec.values.empty() && spec.sea == .71);
        spec = described("(let n 12) (planet (sea 0.4) (landforms plates (count $n) (seed 8)) (seed 5))", &why);
        CHECK(spec.seed == 5 && spec.values == (std::map<std::string, double>{{"count", 12}, {"seed", 8}}) && spec.sea == .4);
        CHECK(described("(planet (seed 5) (landforms noise) (sea 0.3))", &why).sea == .3);
        // Spread over two forms it means the same, with the sea of the landforms
        // unless one of them names another.
        spec = described("(planet (seed 5)) (planet (landforms plates (count 9)) (weather storm))", &why);
        CHECK(spec.seed == 5 && spec.landforms == "plates" && spec.values.at("count") == 9 && spec.sea == .71);
        CHECK(described("(planet (seed 5) (sea 0.2)) (planet (landforms plates))", &why).sea == .2);
        CHECK(described("(planet (seed 5) (landforms plates) (sea 0.6 water))", &why).sea == .6);
        CHECK(described("(planet (seed 5) (sea 1))", &why).sea == 1);
        spec = described("(planet (seed 5) (landforms plates) (sea 1 water) (ice .7 .8 .9))", &why);
        CHECK(spec.sea == 1 && spec.ice && spec.name() == "5-plates-sea1" && !spec.solidFacets);
        {
            const std::string layer = "(planet (seed 5) (landforms plates) (sea 1 water) (ice .7 .8 .9))";
            const std::string optics = "(planet (solid-facets 1.309 .06))";
            const auto solid = described(layer + optics, &why);
            CHECK(solid.solidFacets && solid.solidFacets->ior == 1.309f && solid.solidFacets->rmsSlope == .06f);
            CHECK(solid.name() == spec.name() && solid.ice == spec.ice && !solid.seaWind);
            CHECK(described(layer + "(planet (solid-facets 1 .001))", &why).solidFacets);
            CHECK(described("(planet (seed 5) (solid-facets 3 .5) (sea .6) (ice 1 1 1))", &why).solidFacets);
            for (const auto& bad : {"1", "1 .06 0", ".99 .06", "3.1 .06", "1.2 0", "1.2 .51", "air .01"})
                CHECK(described(layer + "(planet (solid-facets " + bad + "))", &why).seed < 0);
            for (const auto& invalid : {layer + optics + optics, "(planet (seed 5) (sea 1))" + optics,
                                        "(planet (seed 5) (sea 0) (ice 1 1 1))" + optics, layer + optics + "(planet (ground off))",
                                        layer + optics + "(sea-wind (at 0 0) (toward 90) (speed 3))"})
                CHECK(described(invalid, &why).seed < 0 && why.find("solid-facets") != std::string::npos);
        }
        for (const auto& [text, expected] : {std::pair{"(planet (seed 1)\n(sea 0.5 methane))", "Line 3: a sea is of water, and methane is not known yet"},
                                             {"(planet (seed 1) (sea 0.5 7))", "Line 2: a sea is of water"},
                                             {"(planet (seed 1) (sea water))", "Line 2: sea, the share"},
                                             {"(planet (seed 1) (sea 0.5 water water))", "Line 2: sea, the share"},
                                             {"(planet)", "Line 2: planet needs a seed"},
                                             {"(planet (seed 1)\n  (sea 2))", "Line 3: sea, the share of the surface under water, takes a number from 0 to 1, not 2"},
                                             {"(planet (seed 1) (sea 0.99))", "Line 2: sea takes a share from 0 to 0.95 or 1"},
                                             {"(planet (seed 5) (sea 1)) (lake (at 0 0) (r 100) water)", "A continuous sea has no land"},
                                             {"(planet (seed 1) (sea lots))", "Line 2: sea, the share"},
                                             {"; hills\n(planet (seed 1)\n\n(landforms moon))", "Line 5: landforms are noise or plates, not moon"},
                                             {"(planet (seed 1) (landforms plates (count 2)))", "Line 2: count of plates takes a whole number from 3 to 16, not 2"},
                                             {"(planet (seed 1) (landforms plates (count 9.5)))", "Line 2: count of plates"},
                                             {"(planet (seed 1) (landforms plates\n(size 3)))", "Line 3: plates takes count and seed, not size"},
                                             {"(planet (seed 1) (landforms noise (count 9)))", "Line 2: noise takes no parameters, not count"},
                                             {"(planet (seed 1) (landforms plates (count 9) (count 9)))", "Line 2: plates has two of count"},
                                             {"(planet (seed 1) (moons 2))", "Line 2: planet takes seed, radius, landforms, height-map, height-source, weather-grid, cloud-field, sea, weather, cover, substance, snow, scatter, fragments, surface-mix, ground-finish, bare, ice, solid-facets, thermal, air, gas, frame, placement-origin and ground, not moons"},
                                             {"(planet (seed 1) (seed 1))", "Line 2: planet has two of seed"},
                                             {"(planet (seed 1) 7)", "Line 2: planet takes (seed n)"},
                                             {"(planet (seed 1))\n(planet (seed 1))", "Line 3: planet has two of seed"},
                                             {"(planet (seed 1) (sea 0.5))\n(planet (sea 0.4))", "Line 3: planet has two of sea"},
                                             {"(planet (seed 1) (weather 7))", "Line 2: weather of a planet takes a name"},
                                             {"(land (seed 1))\n(planet (seed 1))", "Line 3: a scene has one land or one planet"}}) {
            CHECK(described(text, &why).seed == -1);
            if (why.rfind(expected, 0) != 0) std::fprintf(stderr, "Got \"%s\" for %s\n", why.c_str(), text);
            CHECK(why.rfind(expected, 0) == 0);
        }
        std::ofstream(garden.path().toStdString() + "/ball.inc") << "\n\n(planet (sea 0.5))\n";
        CHECK(described("(include \"" + garden.path().toStdString() + "/ball.inc\")", &why).seed == -1 && why.rfind("ball.inc, line 3: planet needs a seed", 0) == 0);
        {
            const std::string folder = garden.path().toStdString();
            std::ofstream(folder + "/cold.snow") << "# cold\nsnow 2 2 1000\n1 1\n0 1\n";
            std::ofstream(folder + "/short.snow") << "snow 2 2 1000\n1 1\n0\n";
            std::ofstream(folder + "/cold.inc") << "(planet (seed 1) (snow \"cold.snow\"))\n";
            const auto cold = described("(include \"" + folder + "/cold.inc\")", &why).snow;
            CHECK(cold && cold->at(-M_PI / 2).open < 0 && cold->at(M_PI / 2).open == 500);
            CHECK(!described("(planet (seed 1))", &why).snow);
            CHECK(!described("(planet (seed 1)\n(snow \"" + folder + "/none.snow\"))", &why).snow && why.rfind("Line 3: there is no table of snow", 0) == 0);
            CHECK(!described("(planet (seed 1) (snow \"" + folder + "/short.snow\"))", &why).snow && why.find("short.snow: a table of snow needs 2 shares") != std::string::npos);
            const auto bare = described("(planet (seed 1) (bare .12 .11 0.1))", &why).bare;
            CHECK(bare && (*bare)[0] == .12f && (*bare)[2] == .1f && !described("(planet (seed 1))", &why).bare);
            for (const char* wrong : {"(bare)", "(bare .1)", "(bare .1 .1 2)", "(bare a b c)"})
                CHECK(!described(std::string("(planet (seed 1) ") + wrong + ")", &why).bare && why.find("takes red, green and blue from 0 to 1") != std::string::npos);
            const auto ice = described("(planet (seed 1) (landforms plates) (ice .6 .7 .8))", &why);
            CHECK(ice.ice && (*ice.ice)[1] == .7f && !ice.bare && ice.name() == "1-plates");
            CHECK(!described("(planet (seed 1) (snow 7))", &why).snow && why.rfind("Line 2: snow of a planet takes the name of a file", 0) == 0);
        }
        // Numbers as people write them, and a message that finds what is no number.
        {
            const auto rises = [](const std::string& elevation, std::string* why) {
                parametric::SceneData scene;
                why->clear();
                const bool good = parametric::SceneLoader::loadString("; numbers\n(sun (azimuth 218)\n (elevation " + elevation + "))", scene, "", why);
                return good ? parametric::SExpParser(elevation).parse().asNumber() : -1e9;
            };
            const auto numbers = [&]() -> int {
                for (const auto& [text, value] : {std::pair{"0.5", .5}, {".5", .5}, {"-.5", -.5}, {"+.5", .5}, {"-0.5", -.5}, {"+12", 12.}, {"7.", 7.}}) {
                    CHECK(rises(text, &why) == value);
                    CHECK(why.empty());
                }
                CHECK(parametric::Mesh::mapFile("-o .5 -s 0.5 1.5 1 my stone.png") == "my stone.png");
                return 0;
            };
            CHECK(numbers() == 0);
            // Qt takes over the language of the system, and some write 0,5.
            const std::string before = std::setlocale(LC_ALL, nullptr);
            if (std::setlocale(LC_ALL, "de_DE.utf8") || std::setlocale(LC_ALL, "fr_FR.utf8")) CHECK(numbers() == 0);
            else std::puts("No German or French locale here, so nobody checks that numbers keep their point there");
            std::setlocale(LC_ALL, before.c_str());
            for (const auto& [text, expected] : {std::pair{"low", "Line 3: expected a number, not \"low\""}, {"\"0.5\"", "Line 3: expected a number, not \"0.5\""},
                                                 {"-.", "Line 3: expected a number, not \"-.\""}, {"1.2.3", "Line 3: \"1.2.3\" is no number"},
                                                 {".5e1", "Line 3: \".5e1\" is no number"}, {"1e-3", "Line 3: \"1e-3\" is no number"}, {"5deg", "Line 3: \"5deg\" is no number"},
                                                 {"+5x", "Line 3: \"+5x\" is no number"}, {"5-3", "Line 3: \"5-3\" is no number"}, {"0,5", "Line 3: \"0,5\" is no number"}}) {
                CHECK(rises(text, &why) == -1e9);
                if (why != expected) std::fprintf(stderr, "Got \"%s\" for %s\n", why.c_str(), text);
                CHECK(why == expected);
            }
            // The same for forms that check their parts themselves.
            const auto folder = garden.path().toStdString();
            std::ofstream(folder + "/broken.inc") << "\n\n(let up 1.2.3)\n";
            std::ofstream(folder + "/word.inc") << "\n\n(let up low)\n";
            std::ofstream(folder + "/kinds.inc") << "\n\n\n\n(choice kind low high)\n";
            for (const auto& [text, expected] : {std::pair<std::string, std::string>{"\n(camera (at low 1 2) (target 0 0 0))", "Line 2: expected a number, not \"low\""},
                                                 {"\n(let up low)", "Line 2: expected a number, not \"low\""},
                                                 {"\n(let up\n (+ 1 low))", "Line 3: expected a number, not \"low\""},
                                                 {"\n(material 5 (type diffuse))", "Line 2: expected a name, not \"5\""},
                                                 {"\n(sun (5 3))", "Line 2: expected a name, not \"5\""},
                                                 {"(include \"" + folder + "/broken.inc\")", "broken.inc, line 3: \"1.2.3\" is no number"},
                                                 {"(include \"" + folder + "/word.inc\")", "word.inc, line 3: expected a number, not \"low\""},
                                                 {"(include \"" + folder + "/kinds.inc\")\n\n(sun (elevation $kind))", "Line 3: expected a number, not \"low\""}}) {
                parametric::SceneData scene;
                why.clear();
                CHECK(!parametric::SceneLoader::loadString(text, scene, "", &why));
                if (why != expected) std::fprintf(stderr, "Got \"%s\" for %s\n", why.c_str(), text.c_str());
                CHECK(why == expected);
            }
            // The reader names what lacks a part.
            why.clear();
            try {
                parametric::SExpParser("(elevation)").parse()[1].asNumber();
            } catch (const std::exception& e) {
                why = e.what();
            }
            CHECK(why == "Line 1: something is missing at the end of (elevation)");
            // Signs that stand alone still add and subtract.
            for (const char* sum : {"(+ 1 .5)", "(- 2 .5)", "(+ +1 (- -.5))"}) {
                parametric::SceneData scene;
                CHECK(parametric::SceneLoader::loadString(std::string("(let up ") + sum + ")\n(sun (elevation $up))", scene, "", &why));
            }
        }
        // A second planet adds what the first left open, and nothing twice.
        {
            const std::string stuff = "(substance ash (scatter 0.1 0.1 0.1) (absorb 0.2 0.2 0.2))", cloudy = around + " " + stuff + " (planet (weather storm) (cover 0.4) (substance ash))";
            parametric::SceneData sky;
            CHECK(parametric::SceneLoader::loadString(cloudy, sky) && sky.land == 3 && sky.weather == "storm" && std::abs(sky.cloudCover.value_or(-1) - .4) < 1e-9 && sky.cloudsOf == "ash" && sky.suspensions.count("ash") == 1);
            CHECK(sky.planetSpec.cloudField && sky.planetSpec.cloudField->storms.size() == 8 &&
                  sky.planetSpec.cloudField->digest == parametric::loadSkyPreset("storm", .4)->digest);
            parametric::SceneData plain;
            CHECK(parametric::SceneLoader::loadString(around, plain) && plain.weather.empty() && plain.cloudsOf.empty());
            const std::string covers = around.substr(0, around.find("(planet"));
            for (const std::string& wrong : {covers + "(planet (seed 1) (seed 2))", covers + "(land (seed 1) (seed 2))", around + " (planet (seed 4))", around + " (planet (weather fair) (weather storm))",
                                             around + " (planet (weather fair)) (planet (weather storm))", around + " (planet (cover 0.4) (cover 0.5))", around + " (planet (cover 0.99))",
                                             around + " (planet (substance ash))", around + " " + stuff + " (planet (substance ash) (substance ash))", around + " (planet (clouds storm))", covers + "(land (seed 3) (weather storm))"}) {
                parametric::SceneData refused;
                CHECK(!parametric::SceneLoader::loadString(wrong, refused));
            }
        }
        CHECK(loads(base)); // glass casts its light on a land as well
        parametric::SceneData breeze;
        CHECK(parametric::SceneLoader::loadString("(wind (speed 10) (azimuth 90))", breeze) && std::abs(breeze.wind[0] - 10) < 1e-4 && std::abs(breeze.wind[1]) < 1e-4);
        CHECK(breeze.windBlown == 0);
        CHECK(parametric::SceneLoader::loadString("(wind (speed 10) (azimuth 90) (blown 62))", breeze) && breeze.windBlown == 62);
        CHECK(!parametric::SceneLoader::loadString("(wind (speed 10) (azimuth 90) (blown -1))", breeze));
        CHECK(!parametric::SceneLoader::loadString("(wind (speed 10) (color 1))", breeze));
        parametric::SceneData shore, colored, dry;
        const std::string pond = around + " (material water (type liquid) (ior 1.333) (absorb 0.395 0.085 0.0565) (scatter 0.28 0.28 0.205) (ahead 0.924)";
        CHECK(parametric::SceneLoader::loadString(pond + ") (lake (at 0 -900) (r 200) water)" + still, shore) && shore.planetSpec.lakes.size() == 1);
        const auto& water = shore.liquids.at("water");
        CHECK(std::abs(water.backward() - .017f) < 1e-4f && std::abs(water.loss(1) - .09f) < .001f);
        const std::array<float, 3> endless{.004f, .018f, .020f};
        for (int k = 0; k < 3; ++k) CHECK(std::abs(water.endless()[k] / endless[k] - 1) < .02f);
        CHECK(parametric::SceneLoader::loadString(pond + " (deep 0.1 0.2 0.3)) (lake (at 0 -900) (r 200) water)" + still, colored) && colored.liquids.at("water").endless()[1] == .2f);
        CHECK(!parametric::SceneLoader::loadString(pond + ") (lake (at 0 -900) (r 200) stone)" + still, dry));
        CHECK(!parametric::SceneLoader::loadString(pond + " (density 1)) (lake (at 0 -900) (r 200) water)" + still, dry));
        parametric::SceneData light;
        CHECK(parametric::SceneLoader::loadString(pond + " (density 10) (tension 1)) (lake (at 0 -900) (r 200) water)" + still, light));
        for (const double fetch : {40., 400., 900.}) {
            const parametric::Waves w(9, 0, fetch, 9.81, light.liquids.at("water"));
            CHECK(std::isfinite(w.alongRest + w.acrossRest) && std::all_of(w.list.begin(), w.list.end(), [](const auto& one) { return std::isfinite(one.slope); }));
        }
        // The scene's acceleration sets the dispersion of every resolved wave.
        for (const double gravity : {.001, 1.62, 100.}) {
            const parametric::Waves w(6, 0, 5e5, gravity, water);
            CHECK(!w.list.empty() && w.alongRest >= 0 && w.acrossRest >= 0);
            for (const auto& wave : w.list) {
                const double k = std::hypot(wave.kx, wave.kz);
                const double squared = gravity * k + (water.tension / water.density) * k * k * k;
                CHECK(std::abs(wave.speed * wave.speed / squared - 1) < 1e-6 && std::isfinite(wave.slope));
            }
        }
        // A sea of something other than water needs its material before the planet.
        const std::string methane = "(material methane (type liquid) (ior 1.27) (absorb 0.1 0.1 0.1)) ";
        parametric::SceneData titan;
        CHECK(parametric::SceneLoader::loadString(covers + methane + "(planet (seed 1) (sea 0.5 methane))", titan) && titan.planetSpec.seaOf == "methane");
        CHECK(!parametric::SceneLoader::loadString(covers + "(planet (seed 1) (sea 0.5 methane)) " + methane, dry));
        // Still air leaves a mirror, and wind makes slopes as Cox and Munk found them.
        const auto slopes = [](double wind) {
            const parametric::Waves w(wind, 0, 900, 9.81, {});
            double sum = w.alongRest + w.acrossRest;
            for (const auto& one : w.list) sum += .5 * one.slope * one.slope;
            return sum;
        };
        CHECK(slopes(0) == 0 && std::abs(slopes(5) / (.003 + 5.12e-3 * 5) - 1) < .05);
        // Weak wind over a few meters makes no wave as long as the shortest one
        // that is drawn. All slopes are then in the rest, and none is lost or
        // no number.
        for (const double wind : {.5, .51, .6, .75, .9, .96, .97, 1.})
            for (const double fetch : {1., 8., 32.}) {
                const parametric::Waves w(wind, 0, fetch, 9.81, {});
                double sum = w.alongRest + w.acrossRest;
                bool numbers = std::isfinite(sum) && w.alongRest >= 0 && w.acrossRest >= 0;
                for (const auto& one : w.list) sum += .5 * one.slope * one.slope, numbers = numbers && std::isfinite(one.slope + one.kx + one.kz + one.speed + one.phase);
                const double blows = (wind - .5) / 2, whole = (.003 + 5.12e-3 * wind) * blows * blows * (3 - 2 * blows);
                CHECK(numbers && std::abs(sum - whole) <= .05 * whole);
            }
        CHECK(parametric::Waves(.75, 0, 1, 9.81, {}).list.empty() && parametric::Waves(.97, 0, 1, 9.81, {}).list.size() == 48);
        CHECK(!loads(base + still + " (land (seed 3))"));
        CHECK(!loads("(land (seed 3))" + still));
        // Only the authored instances participate in the track, before
        // terrain and scatter slots are allocated by the renderer.
        for (auto& terrain : {base, around}) {
            parametric::SceneData moving;
            CHECK(parametric::SceneLoader::loadString("(track r (key 0 1) (key 2 3)) " + terrain + still +
                " (instance covers (at $r 2 3) file-materials) (instance covers (at 7 0 0) file-materials)", moving));
            const auto mid = parametric::SceneLoader::sample(moving, 1);
            CHECK(mid.patchInstances.size() == 2 && mid.patchInstances[0].x == 2 && mid.patchInstances[1].x == 7);
        }
    }

    parametric::SceneData limited;
    limited.overrides = {{"max-instances", 3}, {"shape", 1}};
    CHECK(parametric::SceneLoader::loadFile("scenes/physics/gumballs.scene", limited));
    PhysicsWorld small(limited.physics);
    CHECK(small.command("repeat", "single"));
    CHECK(batch(small).size() == 3);
    CHECK(!small.command("spawn", "selected"));
    CHECK(small.command("clear") && small.command("spawn", "selected"));
    CHECK(small.instances().size() == 1);

    parametric::SceneData timed;
    CHECK(parametric::SceneLoader::loadString(R"(
        (physics on (gravity 0 0 0))
        (buffer balls (capacity 2))
        (body ball (shape sphere) (material glass) (buffer balls))
        (body other (shape sphere) (material steel))
        (emitter left (bodies ball) (at -1 0 0))
        (emitter right (bodies ball) (at 1 0 0))
        (emitter middle (bodies other) (at 0 0 0))
        (on start (emit left) (emit middle))
        (on (time 0.05) (emit right))
        (on (delay ball 0.1) (impulse 0 2 0))
        (on (tick 12) (for-each balls (impulse 0 0 1)))
    )", timed));
    PhysicsWorld clock(timed.physics);
    clock.advance(.05);
    CHECK(clock.instances().size() == 2);
    CHECK(clock.command("pause"));
    clock.advance(.1);
    CHECK(clock.instances().size() == 2);
    CHECK(clock.command("pause"));
    clock.advance(.05);
    clock.advance(.025);
    const auto early = clock.instances();
    CHECK(early.size() == 3 && early[0].transform.py > 0 && early[2].transform.py == 0);
    CHECK(early[0].transform.pz > 0 && early[2].transform.pz > 0 && early[1].transform.pz == 0);
    clock.advance(.1);
    const auto late = clock.instances();
    CHECK(late[2].transform.py > 0 && late[1].transform.py == 0);
    CHECK(late[0].transform.pz > .13f);
    CHECK(clock.command("restart"));
    clock.advance(.05);
    CHECK(clock.command("clear") && clock.command("spawn", "other"));
    clock.advance(.1);
    CHECK(clock.instances().size() == 1 && clock.instances()[0].transform.pz == -.12f);
    CHECK(clock.instances()[0].transform.py == 1.57f);

    parametric::SceneData data;
    data.overrides = {{"bands", 1}, {"shape", 1}, {"material", 4}};
    CHECK(parametric::SceneLoader::loadFile("scenes/physics/gumballs.scene", data));
    CHECK(data.physics.bands == 13);
    CHECK(data.physics.bodies.at("selected").shape == "sphere");
    PhysicsWorld sim(data.physics);
    for (int i = 0; i < 60; ++i)
        sim.advance(.1);
    CHECK(sim.instances().size() == 8);
    CHECK(sim.key("c") && sim.instances().empty());
    CHECK(sim.key("space"));
    sim.advance(.05);
    CHECK(sim.instances().size() == 1);
    CHECK(sim.move(0, .5, 1, 0) && !sim.move(0, 5, 1, 0));
    CHECK(sim.command("pause"));
    sim.advance(.1);
    CHECK(sim.instances()[0].transform.py == 1);
    CHECK(sim.pick({.5, 1, 8}, {0, 0, -1}) && sim.selected() == 0);
    sim.drag({.5, 1, 8}, {.07, 0, -1});
    CHECK(sim.instances()[0].transform.px > .9);
    sim.release();
    CHECK(sim.command("pause") && sim.impulse(0, -2, 0, 0));
    sim.advance(.1);
    CHECK(sim.instances()[0].transform.px < .9);
    CHECK(!sim.pick({0, 0, 8}, {0, 0, -1}) && sim.selected() == -1);
    CHECK(sim.move(0, 0, 0, 0) && sim.pick({0, 0, 8}, {0, 0, -1}));
    sim.drag({0, 0, 8}, {.1, 0, -1});
    sim.advance(.1);
    CHECK(sim.instances()[0].transform.px > 0);
    CHECK(sim.command("clear") && sim.selected() == -1);
    CHECK(sim.command("clear") && sim.command("repeat", "single"));
    for (int i = 0; i < 27; ++i)
        sim.advance(.1);
    auto pile = sim.instances();
    CHECK(pile.size() == 5 && pile[0].material == "glass" && pile[1].material == "steel" &&
          pile[2].material == "gold" && pile[3].material == "copper" && pile[4].material == "glass");
    CHECK(sim.command("repeat", "single"));
    for (int i = 0; i < 10; ++i)
        sim.advance(.1);
    CHECK(sim.instances().size() == 5);
    parametric::SceneData roomField;
    CHECK(parametric::SceneLoader::loadFile("scenes/showcase/radiance-field.scene", roomField));
    CHECK(LightField::supportsRoom(roomField));
    for (const char* path : {"scenes/showcase/cornell.scene", "scenes/showcase/radiosity.scene"}) {
        parametric::SceneData room;
        CHECK(parametric::SceneLoader::loadFile(path, room));
        const auto& panel = room.csg.primitives().at(5);
        CHECK(panel.param0 == panel.param2 && panel.param0 == roomField.csg.primitives().at(5).param0);
        CHECK(room.materials.materials().at(room.materials.find("light")).emissive == 12);
        CHECK(!LightField::supportsRoom(room));
    }
    const auto metal = roomField.materials.find("mirror");
    CHECK(roomField.materials.materials().at(metal).roughness == .48f);
    roomField.render.caustics = false;
    CHECK(!LightField::supportsRoom(roomField));
    roomField.render.caustics = true;
    roomField.lights.sun.intensity = 1;
    CHECK(!LightField::supportsRoom(roomField));
    roomField.lights.sun.intensity = 0;
    roomField.render.aperture = .1f;
    CHECK(!LightField::supportsRoom(roomField));

    parametric::SceneData pendant;
    CHECK(parametric::SceneLoader::loadFile("scenes/physics/pendant.scene", pendant));
    CHECK(pendant.render.lensSamples == 4 && indoor.render.lensSamples == 4);
    CHECK(pendant.render.focalLength == 37 && pendant.physics.pattern == "solid");
    CHECK(pendant.render.aperture == 0 && pendant.render.focusDistance == 6.28f);
    CHECK(indoor.render.aperture == 0 && indoor.physics.source.empty());
    CHECK(pendant.render.lensSampling == parametric::LensSampling::Meshes);
    CHECK(indoor.render.lensSampling == parametric::LensSampling::Meshes);
    CHECK(pendant.physics.source == "filament" && pendant.physics.sourceRadius > 0);
    CHECK(std::abs(pendant.physics.intensity - 96) < .001);
    CHECK(pendant.physics.sourcePrimitive < pendant.csg.primitiveCount());
    CHECK(!LightField::supportsRoom(pendant));
    CHECK(std::abs(pendant.physics.sourceLength - .048) < 1e-6);
    CHECK(std::abs(pendant.physics.lightY + 1.28) < 1e-6);
    CHECK(pendant.render.causticCellSize == .016f);
    parametric::SceneData resizedLamp;
    resizedLamp.overrides = {{"lamp-radius", .006}, {"filament-length", .08}};
    CHECK(parametric::SceneLoader::loadFile("scenes/physics/pendant.scene", resizedLamp));
    CHECK(std::abs(resizedLamp.physics.intensity - 96) < .001);
    CHECK(std::abs(resizedLamp.physics.lightY + 1.28) < 1e-6);
    CHECK(display.physics.sourceLength == 0);
    for (const auto& primitive : pendant.csg.primitives())
        CHECK(std::abs(primitive.x) < 12 && std::abs(primitive.z) < 11);
    CHECK(pendant.physics.pendulum->twist > 0);
    CHECK(pendant.variables.at("gallery-light").value < .2);
    parametric::SceneData dark;
    dark.overrides = {{"brightness", 0}};
    CHECK(parametric::SceneLoader::loadFile("scenes/physics/pendant.scene", dark));
    CHECK(dark.physics.intensity == 0);
    CHECK(pendant.physics.metersPerUnit == .3);
    CHECK(pendant.physics.pendulum->damping == .035);
    CHECK(pendant.physics.pendulum->speed < .25);
    CHECK(pendant.physics.bodies.at("jewel").scale == 1 && pendant.physics.bodies.at("jewel").material == "diamond");
    // Disturb an initially stationary bob below Bullet's normal sleep
    // threshold. It should keep swinging, and stronger damping should settle it.
    auto residual = [&](double damping) {
        auto scene = pendant.physics;
        auto& params = *scene.pendulum;
        params.speed = params.twist = 0;
        params.damping = params.angularDamping = damping;
        PhysicsWorld world(scene);
        world.advance(.1);
        world.move(0, .03f, .2f, 0);
        double peak = 0;
        for (int i = 0; i < 200; ++i) {
            world.advance(.1);
            if (i >= 180) peak = std::max(peak, std::abs(double(world.instances()[0].transform.px)));
        }
        return peak;
    };
    const double gentle = residual(.035), strong = residual(.65);
    CHECK(gentle > .01 && gentle < .03 && strong < .001);
    parametric::SceneData tour;
    CHECK(parametric::SceneLoader::loadFile("scenes/physics/pendant-tour.scene", tour));
    CHECK(tour.animated.count("camera") && tour.render.aperture == 0);
    const auto& cuts = pendant.variables.at("cut").options;
    for (const std::string shape : {"dragon", "teapot"}) {
        auto option = std::find_if(cuts.begin(), cuts.end(), [&](const auto& cut) {
            return cut.asSymbol() == shape;
        });
        CHECK(option != cuts.end());
        for (const char* path : {"scenes/physics/pendant.scene", "scenes/physics/pendant-tour.scene"}) {
            parametric::SceneData selected;
            selected.overrides["cut"] = double(option - cuts.begin());
            CHECK(parametric::SceneLoader::loadFile(path, selected));
            PhysicsWorld hanging(selected.physics);
            if (shape == "dragon") CHECK(sameDragon(hanging));
            hanging.advance(.1); // The four fixed emitters run on the simulation clock.
            CHECK(hanging.instances().size() == 5 && hanging.chain());
            const auto bob = hanging.instances().front();
            CHECK(bob.shape == shape && bob.material == (shape == "dragon" ? "amber-glass" : "silver"));
            CHECK(bob.transform.scale == 2 && hanging.instances()[2].transform.scale == 1);
            CHECK(hanging.move(0, .45f, .2f, 0));
            float links[12], model[12];
            hanging.chain()->transform.worldFromLocal(links);
            hanging.instances().front().transform.worldFromLocal(model);
            const auto& mount = *selected.physics.pendulum;
            for (int j = 0; j < 3; ++j) {
                CHECK(std::abs(links[4*j+3] - mount.length * links[4*j+2] - mount.anchor[j]) < .001);
                CHECK(std::abs(model[4*j+1] / bob.transform.scale + links[4*j+2]) < .001);
            }
        }
    }
    PhysicsWorld swing(tour.physics);
    CHECK(swing.meshes().at("step-cut").triangles.size() > 130);
    CHECK(swing.meshes().at("prism").triangles.size() == 8);
    CHECK(swing.chain() && swing.chain()->material == "gold-link");
    CHECK(swing.command("pause"));
    CHECK(swing.pick({0, .2, 5}, {0, 0, -1}) && swing.selected() == 0);
    swing.drag({0, .2, 5}, {.15, 0, -1});
    auto reach = [](auto t) {
        return std::hypot(t.px, t.py - 2.35, t.pz);
    };
    CHECK(swing.instances()[0].transform.px > .5);
    CHECK(std::abs(reach(swing.instances()[0].transform) - 2.15) < .001);
    swing.release();
    CHECK(swing.command("restart"));
    swing.advance(.1);
    CHECK(swing.instances().size() == 5);
    const auto displayGems = swing.instances();
    CHECK(displayGems[2].material == "ruby" && displayGems[3].material == "emerald" && displayGems[4].material == "sapphire");
    for (size_t i = 2; i < displayGems.size(); ++i) {
        CHECK(displayGems[i].fixed && displayGems[i].shape == "round-brilliant");
        if (i > 2) CHECK(displayGems[i-1].transform.px < displayGems[i].transform.px);
    }
    CHECK(swing.instances()[1].shape == "prism" && swing.instances()[1].fixed);
    const auto launch = swing.instances()[0].transform;
    CHECK(launch.px > .1 && launch.pz > launch.px);
    float nearZ = 0, farZ = 0;
    for (int i = 0; i < 35; ++i) {
        swing.advance(.1);
        const float z = swing.instances()[0].transform.pz;
        nearZ = std::max(nearZ, z);
        farZ = std::min(farZ, z);
    }
    CHECK(nearZ > .8 && farZ < -.8);
    CHECK(swing.command("restart"));
    swing.advance(.1);
    CHECK(std::abs(swing.instances()[0].transform.px - launch.px) < .0001);
    CHECK(swing.pick({launch.px, launch.py, 5}, {0, 0, -1}) && swing.selected() == 0);
    swing.drag({launch.px, launch.py, 5}, {-.16, .04, -1});
    swing.advance(.1);
    swing.release();
    CHECK(swing.instances()[0].transform.px < launch.px);
    for (int i=0;i<60;++i) {
        swing.advance(.1);
        CHECK(std::abs(reach(swing.instances()[0].transform) - 2.15) < .04);
    }
    CHECK(swing.command("clear") && !swing.chain());
    parametric::SceneData collision;
    CHECK(parametric::SceneLoader::loadFile("scenes/physics/collision.scene", collision));
    CHECK(collision.physics.metersPerUnit == .1);
    PhysicsWorld pair(collision.physics);
    for (int i = 0; i < 4; i++)
        pair.advance(.1);
    CHECK(pair.instances().empty());
    for (int i = 0; i < 2; i++)
        pair.advance(.1);
    CHECK(pair.instances().size() == 2);
    CHECK(pair.instances()[0].transform.px < 0 && pair.instances()[1].transform.px > 0);

    SceneSession session(false, false);
    int loads = 0;
    double radius = 0;
    QJsonArray last;
    QPointer<QWidget> viewer;
    QString initialViewToken;
    session.createWindow = [&](std::unique_ptr<SceneSession::Scene> scene) {
        loads++;
        initialViewToken = session.launchRestore;
        if (scene->variables.count("radius"))
            radius = scene->variables.at("radius").value;
        session.dispatch = [&](const QJsonArray& args) {
            last = args;
            return true;
        };
        session.ready();
        auto widget = std::make_unique<QWidget>();
        viewer = widget.get();
        return widget;
    };
    CHECK(session.open("scenes/lens-study.scene")); // Legacy flat path
    CHECK(radius == 1);
    CHECK(session.path.endsWith("optics/lens-study.scene"));
    auto* lensGraph = session.findChild<QTreeWidget*>("relationshipsTree");
    CHECK(lensGraph);
    auto lens = lensGraph->findItems("material lens", Qt::MatchExactly | Qt::MatchRecursive);
    CHECK(lens.size() == 1);
    lensGraph->itemActivated(lens.first(), 0);
    CHECK(session.findChild<QPlainTextEdit*>("sceneEditor")->textCursor().block().text().startsWith("(material lens"));
    CHECK(session.command({"set", "radius", 1.25}));
    CHECK(radius == 1.25 && loads == 2);
    CHECK(!session.command({"set", "radius", 20}));
    CHECK(loads == 2 && radius == 1.25);
    CHECK(!session.command({"move", -1, 0, 0, 0}));
    CHECK(session.command({"move", 0, 1, 2, 3}));
    CHECK(last[0] == "move");
    QKeyEvent next(QEvent::KeyPress, Qt::Key_PageDown, Qt::ControlModifier);
    session.show();
    app.processEvents();
    QApplication::sendEvent(&session, &next);
    app.processEvents();
    CHECK(loads == 3 && session.path.endsWith("lighting.scene"));
    // A viewer that cannot close yet keeps its scene until it can. Of several
    // wishes the last one counts.
    bool compiling = true;
    session.busy = [&] { return compiling; };
    const auto pass = [&](int milliseconds) {
        QTimer::singleShot(milliseconds, &app, [&] { app.exit(); });
        app.exec();
    };
    CHECK(session.open("scenes/optics/lens-study.scene") && session.open("scenes/optics/glass-sphere.scene"));
    pass(300);
    CHECK(loads == 3 && session.path.endsWith("lighting.scene"));
    compiling = false;
    pass(600);
    CHECK(loads == 4 && session.path.endsWith("glass-sphere.scene"));
    pass(300);
    CHECK(loads == 4);
    // One scene after another by name, in one session. What does not fit one
    // scene, or does not load, leaves the open one as it is.
    for (const char* name : {"planet", "pendant", "Meadow"}) {
        const int before = loads;
        const QPointer<QWidget> old = viewer;
        CHECK(session.command({"scene", name}) && loads == before + 1 && !old && viewer);
    }
    CHECK(session.path.endsWith("planet/cornell-meadow.scene"));
    {
        const int before = loads;
        CHECK(session.run("scene weather").startsWith("weather could be weather-") && session.run("scene pendnat").contains("Did you mean pendant"));
        CHECK(session.run("scene qqqqqqqqqq").endsWith("Type scene for the list."));
        CHECK(session.run("scene").isEmpty() && session.command({"scene"}) && !session.command({"scene", 7}));
        session.here = [] { commands::Here h; h.exporting = true; return h; };
        CHECK(session.run("scene pendant").contains("cancel-export"));
        session.here = nullptr;
        QTemporaryDir folder;
        const auto broken = folder.filePath("broken.scene");
        QFile file(broken);
        CHECK(file.open(QIODevice::WriteOnly) && file.write("(nothing\n") > 0);
        file.close();
        CHECK(session.run("scene " + broken).contains("did not open"));
        CHECK(loads == before && session.path.endsWith("planet/cornell-meadow.scene"));
    }
    // Only this explicit replacement gets its pose. A rejected or missing
    // token cannot leak into the next ordinary open.
    CHECK(!session.command({"scene-view","pendant"}) && !session.command({"scene-view","pendant",""}));
    CHECK(session.command({"scene-view","pendant","YXNkZg"}) && initialViewToken == "YXNkZg" && session.launchRestore.isEmpty());
    CHECK(!session.command({"scene-view","qqqqqqqqqq","YXNkZg"}) && session.launchRestore.isEmpty());
    CHECK(session.open("scenes/physics/gumballs.scene") && initialViewToken.isEmpty());
    auto* project = session.findChild<QTreeWidget*>("projectTree");
    auto* shade = session.findChild<QToolButton*>("projectToggle");
    auto* files = session.findChild<QTreeWidget*>("sceneFilesTree");
    auto* links = session.findChild<QTreeWidget*>("relationshipsTree");
    CHECK(project && shade && files && links);
    shade->click();
    CHECK(project->isHidden() && files->isVisible() && links->isVisible());
    shade->click();
    CHECK(project->isVisible());
    auto matches = [](QTreeWidget* tree, QString text) {
        return tree->findItems(text, Qt::MatchContains | Qt::MatchRecursive);
    };
    CHECK(files->topLevelItemCount() == 1 && files->topLevelItem(0)->childCount() == 4);
    CHECK(matches(files, "case-scale.inc").size() == 1);
    auto worlds = matches(files, "world.inc");
    CHECK(worlds.size() == 1 && worlds.first()->parent()->text(0).endsWith("physics.inc"));
    auto dispensers = matches(files, "dispenser.inc");
    CHECK(dispensers.size() == 1);
    auto drops = matches(links, "body selected");
    CHECK(!drops.isEmpty() && !matches(links, "buffer drops").isEmpty());
    CHECK(!matches(links, "palette random").isEmpty());
    CHECK(!matches(links, "palette gems").isEmpty());
    CHECK(!matches(links, "material amethyst").isEmpty());
    links->itemActivated(drops.first(), 0);
    auto* tabs = session.findChild<QTabBar*>("sourceTabs");
    auto* pane = session.findChild<QPlainTextEdit*>("sceneEditor");
    CHECK(tabs && tabs->count() == 2 && tabs->currentIndex() == 1);
    CHECK(pane && !pane->isReadOnly() && pane->textCursor().block().text().contains("(body selected"));
    files->itemActivated(dispensers.first(), 0);
    CHECK(tabs->count() == 2);
    tabs->setCurrentIndex(0);
    CHECK(pane->toPlainText().contains("lib/dispenser.inc"));
    session.activateWindow();
    app.processEvents();
    CHECK(session.command({"call", "batch"}));
    CHECK(last[1] == "batch");
    auto* dock = session.findChild<QDockWidget*>("developerDock");
    CHECK(dock && !dock->isVisible());
    auto* targets = session.findChild<QComboBox*>("physicsTargets");
    CHECK(targets);
    session.updateBodies(pile, 0, false);
    CHECK(targets->count() == 6 && targets->currentIndex() == 1);
    targets->setCurrentIndex(2);
    CHECK(last[0] == "select" && last[1] == 1);
    session.updateBodies({}, -1, false);
    CHECK(targets->count() == 1);
    auto* palette = session.findChild<QAction*>("commandPalette");
    CHECK(palette);
    QKeyEvent showPalette(QEvent::KeyPress, Qt::Key_Return, Qt::ControlModifier);
    QApplication::sendEvent(session.findChild<QPlainTextEdit*>("sceneEditor"), &showPalette);
    app.processEvents();
    auto* input = session.findChild<QLineEdit*>("commandLine");
    auto* list = session.findChild<QListWidget*>("commandMatches");
    CHECK(input && input->hasFocus() && list && list->isVisible() && !QApplication::activeModalWidget());
    app.processEvents();
    CHECK(list->height() > list->sizeHintForRow(0) && list->width() > 300);
    input->setText("@lib/material");
    CHECK(list->count() == 1);
    input->setText("dispens");
    QKeyEvent tab(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
    QApplication::sendEvent(input, &tab);
    CHECK(input->text() == "Dispense" && list->count() == 1);
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(input, &enter);
    CHECK(!list->isVisible() && last[0] == "emit" && last[1] == "single");
    CHECK(!session.command({"mode", "quality"}));
    CHECK(session.open("scenes/physics/pendant.scene"));
    const int lensLoads = loads;
    auto* diameter = session.findChild<QDoubleSpinBox*>("aperture");
    auto* focus = session.findChild<QDoubleSpinBox*>("focus-distance");
    auto* focal = session.findChild<QDoubleSpinBox*>("focal-length");
    auto* range = session.findChild<QLabel*>("focusRange");
    CHECK(diameter && focus && focal && range);
    auto clickLens = [&](const QString& name) {
        for (auto* b : session.findChildren<QPushButton*>())
            if (b->text() == name) {
                b->click();
                return true;
            }
        return false;
    };
    CHECK(diameter->value() == 0);
    diameter->setValue(.16);
    CHECK(clickLens("Stop down") && std::abs(diameter->value() - .1131) < .0001);
    CHECK(clickLens("Open up") && std::abs(diameter->value() - .16) < .0002);
    CHECK(clickLens("Deep focus") && std::abs(diameter->value() - .0122) < .0001);
    CHECK(last[0] == "lens" && last[3] == diameter->value());
    CHECK(clickLens("Pinhole") && last[3] == 0 && range->text().contains("all distances"));
    focus->setValue(7);
    focal->setValue(50);
    CHECK(last[1] == 50 && last[2] == 7);
    CHECK(clickLens("Reset lens") && last[1] == 37 && last[2] == 6.28 && last[3] == 0);
    auto control = [&](QString name) -> QDoubleSpinBox* {
        for (auto* box : session.findChildren<QDoubleSpinBox*>())
            if (box->accessibleName() == name) return box;
        return nullptr;
    };
    auto* speed = control("Orbit speed");
    auto* distance = control("Orbit distance");
    auto* targetZ = control("Orbit target Z");
    CHECK(speed && distance && targetZ);
    session.updateOrbit(1, 2, 3, 5.9f, 0);
    CHECK(last[0] == "lens" && distance->value() == 5.9 && targetZ->value() == 3);
    CHECK(clickLens("Start orbit") && last[0] == "orbit" && last[1] == 20);
    speed->setValue(-12);
    CHECK(last[0] == "orbit" && last[1] == -12);
    distance->setValue(8);
    CHECK(last[0] == "distance" && last[1] == 8);
    targetZ->setValue(-4);
    CHECK(last[0] == "target" && last[1] == 1 && last[2] == 2 && last[3] == -4);
    CHECK(clickLens("Stop orbit") && last[0] == "orbit" && last[1] == 0);
    CHECK(clickLens("Start orbit") && last[1] == -12);
    CHECK(!session.command({"orbit", 361}) && !session.command({"orbit", "yes"}));
    CHECK(!session.command({"distance", 0}) && !session.command({"distance", -1}));
    auto* aa = session.findChild<QCheckBox*>("antialias");
    CHECK(aa && aa->isChecked());
    aa->click();
    CHECK(last[0] == "antialias" && last[1].isBool() && !last[1].toBool());
    CHECK(!session.command({"antialias", 1}) && !session.command({"antialias"}));
    CHECK(session.command({"antialias", true}) && aa->isChecked());
    auto* walkBox = session.findChild<QCheckBox*>("walk");
    auto* walkItem = session.findChild<QAction*>("walkAction");
    CHECK(walkBox && !walkBox->isChecked() && walkItem && !walkItem->isChecked());
    CHECK(!walkItem->autoRepeat()); // holding F7 toggles once
    walkBox->click();
    CHECK(last[0] == "walk" && last[1].toBool());
    session.updateWalk(true); // the viewer confirms, whichever control asked
    CHECK(walkBox->isChecked() && walkItem->isChecked());
    walkItem->trigger();
    CHECK(last[0] == "walk" && !last[1].toBool(true));
    session.updateWalk(false);
    CHECK(!walkBox->isChecked() && !walkItem->isChecked());
    CHECK(!session.command({"walk"}) && !session.command({"walk", 1}));
    CHECK(loads == lensLoads);
    for (const auto& name : {"park-mirror.scene", "park-bench.scene"}) {
        auto rows = matches(project, name);
        CHECK(rows.size() == 1);
        project->itemActivated(rows.first(), 0);
        app.processEvents();
        CHECK(session.path.endsWith(name));
        CHECK(clickLens("Wide (W)") && last == QJsonArray({"viewpoint", "wide"}));
        CHECK(clickLens("Home") && last == QJsonArray({"viewpoint", "home"}));
        if (session.path.endsWith("park-mirror.scene"))
            CHECK(clickLens("Drop teapot") && last == QJsonArray({"emit", "drop"}));
    }
    CHECK(clickLens("Drop gem") && last == QJsonArray({"emit", "single"}));
    CHECK(clickLens("Auto drop / stop") && last == QJsonArray({"repeat", "single"}));
    CHECK(clickLens("Drop on hillside") && last == QJsonArray({"emit", "hillside"}));
    CHECK(!session.command({"save-image", "image.ply"}));
    CHECK(!session.command({"export-ply", "image.png"}));
    CHECK(!session.command({"splat-geometry", 1}));
    CHECK(session.command({"show-splats", true}) && last[0] == "show-splats" && last[1].toBool());
    CHECK(!session.command({"show-splats"}) && !session.command({"show-splats", 1}));
    CHECK(session.command({"exposure", -1.5}) && session.command({"exposure", 2, false}) && last[2] == false);
    CHECK(!session.command({"exposure", "spot"}) && !session.command({"exposure", 17}) && !session.command({"exposure", 0, 1}));
    CHECK(session.command({"splat-count", 3000000}) && last[1] == 3000000);
    CHECK(!session.command({"splat-count", 0}) && !session.command({"splat-count", 5000000}));
    CHECK(session.command({"splat-size", .3}) && last[1] == .3);
    CHECK(!session.command({"splat-size", 0}) && !session.command({"splat-size", 2}));
    CHECK(session.command({"export-ply", "new.ply"}) && last[1] == "new.ply");
    CHECK(session.command({"export-ply", "new.ply", 24, 64}) && last[3] == 64);
    CHECK(!session.command({"export-ply", "new.ply", 65, 1}));
    CHECK(!session.command({"export-ply", "new.ply", 12, 0}));
    CHECK(session.command({"cancel-export"}));
    CHECK(session.command({"save-image", "view.png"}) && last[1] == "view.png");
    CHECK(session.open("scenes/optics/caustics-box.scene"));
    CHECK(!session.findChildren<QComboBox*>().isEmpty());
    CHECK(session.command({"set", "azimuth", 90}));
    QTemporaryDir temp;
    CHECK(temp.isValid());
    const auto file = temp.filePath("test.scene");
    QFile source(file);
    CHECK(source.open(QIODevice::WriteOnly));
    source.write("(var radius 1 0.1 4)\n");
    source.close();
    CHECK(session.open(file));
    session.show();
    app.processEvents();
    auto* editor = session.findChild<QPlainTextEdit*>("sceneEditor");
    auto* run = session.findChild<QPushButton*>("preview");
    auto* split = session.findChild<QSplitter*>();
    CHECK(split && split->count() == 2 && run && editor && viewer->isVisible());
    CHECK(!editor->document()->isModified());
    QFile library(temp.filePath("values.inc"));
    CHECK(library.open(QIODevice::WriteOnly));
    library.write("(var radius 1 0.1 4)");
    library.close();
    editor->setPlainText("(include \"values.inc\")");
    editor->insertPlainText("; draft\n");
    run->click();
    files->itemActivated(files->topLevelItem(0)->child(0), 0);
    CHECK(tabs->currentIndex() == 1);
    editor->selectAll();
    editor->insertPlainText("(var radius 3 0.1 4)");
    run->click();
    CHECK(radius == 3 && session.path == file);
    CHECK(session.save());
    CHECK(library.open(QIODevice::ReadOnly) && library.readAll().contains("radius 3"));
    library.close();
    tabs->setCurrentIndex(0);
    CHECK(editor->toPlainText().contains("draft") && editor->document()->isModified());
    editor->undo();
    CHECK(session.open(file));
    auto* original = viewer.data();
    QFile loop(temp.filePath("loop.inc"));
    CHECK(loop.open(QIODevice::WriteOnly));
    loop.write("(include \"./test.scene\") (action b (call a))");
    loop.close();
    editor->setPlainText(R"(
        (include "loop.inc")
        (include "./loop.inc")
        (include "missing.inc")
        (action a (call b))
    )");
    run->click();
    CHECK(viewer == original);
    CHECK(matches(files, "(cycle)").size() == 1 && matches(files, "(shared)").size() == 1);
    CHECK(matches(files, "(unavailable)").size() == 1);
    auto cycles = matches(links, "(cycle)");
    CHECK(cycles.size() == 1 && cycles.first()->childCount() == 0);
    links->itemActivated(cycles.first(), 0);
    CHECK(links->currentItem() && links->currentItem()->childCount() == 1);
    tabs->setCurrentIndex(0);
    editor->setPlainText(QString(5000, '('));
    run->click();
    CHECK(viewer == original && !matches(files, "nesting").isEmpty());
    CHECK(session.open(file));
    original = viewer.data();
    editor->moveCursor(QTextCursor::End);
    editor->insertPlainText("(unfinished");
    run->click();
    CHECK(viewer == original && editor->document()->isModified());
    CHECK(session.findChild<QLabel*>("diagnostics")->isVisible());
    editor->undo();
    editor->selectAll();
    editor->insertPlainText("(var radius 2 0.1 4)\n");
    run->click();
    CHECK(radius == 2 && viewer != original);
    CHECK(editor->document()->isModified());
    CHECK(source.open(QIODevice::ReadOnly));
    CHECK(source.readAll().contains("radius 1"));
    source.close();
    CHECK(session.save() && !editor->document()->isModified());
    CHECK(source.open(QIODevice::ReadOnly));
    CHECK(source.readAll().contains("radius 2"));
    source.close();
    editor->insertPlainText("; draft");
    QTimer::singleShot(0, [] {
        if (auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
            dialog->button(QMessageBox::Cancel)->click();
    });
    CHECK(!session.open("scenes/optics/lens-study.scene"));
    CHECK(session.path == file && editor->toPlainText().contains("draft"));
    editor->undo();
    CHECK(session.open("scenes/optics/lens-study.scene"));
    CHECK(session.findChild<QPlainTextEdit*>("sceneEditor") == editor);
    CHECK(session.findChild<QSplitter*>() == split);
    CHECK(editor->toPlainText().contains("material lens"));
    SceneSession direct(false, false, true);
    direct.createWindow = [](auto) { return std::make_unique<QObject>(); };
    CHECK(direct.open(file) && !direct.findChild<QPlainTextEdit*>());

    // In a bare window each scene has a window of its own, which looks like the
    // one before: its size, maximized and full screen.
    SceneSession bare(false, false, true);
    QPointer<QWindow> shown;
    std::vector<int> widths; // that it has had since it was made
    bare.createWindow = [&](auto) {
        auto fresh = std::make_unique<QWindow>();
        fresh->resize(800, 600);
        shown = fresh.get();
        widths.clear();
        QObject::connect(shown, &QWindow::widthChanged, shown, [&](int width) { widths.push_back(width); });
        return fresh;
    };
    const auto another = [&] {
        const QPointer<QWindow> old = shown;
        app.processEvents();
        const bool opened = bare.open(file);
        app.processEvents();
        return opened && !old && shown;
    };
    CHECK(another() && shown->size() == QSize(800, 600) && shown->windowStates() == Qt::WindowNoState);
    shown->resize(1000, 700);
    CHECK(another() && shown->size() == QSize(1000, 700) && shown->windowStates() == Qt::WindowNoState);
    for (const auto state : {Qt::WindowMaximized, Qt::WindowFullScreen}) {
        // When the desktop does it, the size arrives before the state.
        shown->resize(1500, 900);
        QResizeEvent early(shown->size(), QSize(1000, 700));
        app.sendEvent(shown, &early);
        shown->setWindowStates(state);
        // The first width is the one to go back to, also after two scenes.
        for (int times = 0; times < 2; ++times)
            CHECK(another() && shown->windowStates() == state && shown->width() != 1000 && !widths.empty() && widths[0] == 1000);
        shown->showNormal();
        shown->resize(1000, 700); // the offscreen display knows no size to go back to here
        CHECK(another() && shown->size() == QSize(1000, 700) && shown->windowStates() == Qt::WindowNoState);
    }
    shown->showMinimized();
    CHECK(another() && shown->size() == QSize(1000, 700) && shown->windowStates() == Qt::WindowNoState);
    CHECK(shown->isVisible());
    return 0;
}
