// Menu "{name}": turns the two FBX files into VRChat avatars (Avatars SDK 3).
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.Animations;
using UnityEngine;
#if VRC_SDK_VRCSDK3
using VRC.Dynamics;
using VRC.SDK3.Avatars.Components;
using VRC.SDK3.Avatars.ScriptableObjects;
using VRC.SDK3.Dynamics.PhysBone.Components;
using VRC.SDKBase;
#endif

public static class {name}Setup
{
#if !VRC_SDK_VRCSDK3
    [MenuItem("{name}/一键设置")]
    static void NoSdk()
    {
        EditorUtility.DisplayDialog("{name}", "没有找到 VRChat Avatars SDK。请先用 VCC（Creator Companion）建立 Avatar 项目，再把 {name} 文件夹放进来。", "好");
    }
#else
    const string Gen = "Generated";
    static string Dir;

    static readonly string[] Visemes = { "sil", "pp", "ff", "th", "dd", "kk", "ch", "ss", "nn", "rr", "aa", "e", "ih", "oh", "ou" };
    static readonly string[] FaceShapes = { "Wink_L", "Wink_R", "EyesSmile", "EyesClosed", "Grin", "Frown", "MouthOpen", "MouthO", "BrowSad", "BrowAngry", "Blush" };

    class Face
    {
        public string Name; public string[] Shapes; public int Gesture; public bool Eyes, Mouth;
        public Face(string name, int gesture, bool eyes, bool mouth, params string[] shapes) { Name = name; Gesture = gesture; Eyes = eyes; Mouth = mouth; Shapes = shapes; }
    }
    // Gesture: 1 fist, 2 open hand, 3 point, 4 victory, 5 rock'n'roll, 6 gun, 7 thumbs up. 0 = menu only.
    static readonly Face[] Faces = {
        new Face("笑", 4, true, false, "EyesSmile"),
        new Face("眨眼", 6, true, false, "Wink_L"),
        new Face("惊讶", 2, false, true, "MouthO"),
        new Face("生气", 3, false, true, "BrowAngry", "Frown"),
        new Face("困扰", 5, false, false, "BrowSad"),
        new Face("害羞", 7, false, false, "BrowSad", "Blush"),
        new Face("闭眼", 0, true, false, "EyesClosed"),
    };

    [MenuItem("{name}/一键设置")]
    static void Run()
    {
        string[] found = AssetDatabase.FindAssets("{name}Setup t:MonoScript");
        Dir = Path.GetDirectoryName(Path.GetDirectoryName(AssetDatabase.GUIDToAssetPath(found[0]))).Replace('\\', '/');
        if (!AssetDatabase.IsValidFolder(Dir + "/" + Gen)) AssetDatabase.CreateFolder(Dir, Gen);
        Texture(Dir + "/{name}_Body.png", 2048, 1024);
        Texture(Dir + "/{name}_Face.png", 1024, 512);
        var log = new List<string>();
        Build("{name}_PC", "{name} PC", 0f, false, log);
        Build("{name}_Quest", "{name} Quest", 1.5f, true, log);
        AssetDatabase.SaveAssets();
        string text = string.Join("\n", log.ToArray());
        Debug.Log("[{name}] " + text);
        EditorUtility.DisplayDialog("{name}", text, "好");
    }

    static void Texture(string path, int size, int mobile)
    {
        var t = (TextureImporter)AssetImporter.GetAtPath(path);
        t.maxTextureSize = size;
        t.streamingMipmaps = true; // the SDK asks for it
        var a = t.GetPlatformTextureSettings("Android");
        a.overridden = true; a.maxTextureSize = mobile; a.format = TextureImporterFormat.ASTC_6x6;
        t.SetPlatformTextureSettings(a);
        t.SaveAndReimport();
    }

    static GameObject Import(string path)
    {
        var m = (ModelImporter)AssetImporter.GetAtPath(path);
        m.isReadable = true; // unreadable meshes rank Very Poor
        m.importBlendShapes = true;
        m.importBlendShapeNormals = ModelImporterNormals.None;
        m.importAnimation = false; m.importCameras = false; m.importLights = false;
        m.materialImportMode = ModelImporterMaterialImportMode.None;
        m.animationType = ModelImporterAnimationType.Generic;
        m.SaveAndReimport();
        var go = AssetDatabase.LoadAssetAtPath<GameObject>(path);

        var human = new List<HumanBone>();
        System.Action<string, string> map = (h, b) => {
            var hb = new HumanBone(); hb.humanName = h; hb.boneName = b; hb.limit.useDefaultValues = true; human.Add(hb);
        };
        map("Hips", "Hips"); map("Spine", "Spine"); map("Chest", "Spine1"); map("Neck", "Neck"); map("Head", "Head");
        string[] fingers = { "Thumb", "Index", "Middle", "Ring", "Pinky" };
        string[] unity = { "Thumb", "Index", "Middle", "Ring", "Little" };
        string[] joint = { "Proximal", "Intermediate", "Distal" };
        foreach (string s in new[] { "Left", "Right" })
        {
            map(s + "Shoulder", s + "Shoulder"); map(s + "UpperArm", s + "Arm"); map(s + "LowerArm", s + "ForeArm"); map(s + "Hand", s + "Hand");
            map(s + "UpperLeg", s + "UpLeg"); map(s + "LowerLeg", s + "Leg"); map(s + "Foot", s + "Foot"); map(s + "Toes", s + "ToeBase");
            for (int f = 0; f < 5; f++) for (int j = 0; j < 3; j++) map(s + " " + unity[f] + " " + joint[j], s + "Hand" + fingers[f] + (j + 1));
        }
        var skeleton = new List<SkeletonBone>();
        foreach (Transform t in go.GetComponentsInChildren<Transform>(true))
        {
            var b = new SkeletonBone(); b.name = t.name; b.position = t.localPosition; b.rotation = t.localRotation; b.scale = t.localScale; skeleton.Add(b);
        }
        var d = new HumanDescription();
        d.human = human.ToArray(); d.skeleton = skeleton.ToArray();
        d.upperArmTwist = .5f; d.lowerArmTwist = .5f; d.upperLegTwist = .5f; d.lowerLegTwist = .5f; d.armStretch = .05f; d.legStretch = .05f; d.feetSpacing = 0f; d.hasTranslationDoF = false;
        m.animationType = ModelImporterAnimationType.Human;
        m.avatarSetup = ModelImporterAvatarSetup.CreateFromThisModel;
        m.humanDescription = d;
        m.SaveAndReimport();
        return AssetDatabase.LoadAssetAtPath<GameObject>(path);
    }

    static Material Mat(string name, string texture)
    {
        string path = Dir + "/" + Gen + "/" + name + ".mat";
        var m = AssetDatabase.LoadAssetAtPath<Material>(path);
        if (m != null) return m; // keep what the user changed
        var shader = Shader.Find("VRChat/Mobile/Toon Lit");
        if (shader == null) shader = Shader.Find("Unlit/Texture");
        m = new Material(shader);
        m.mainTexture = AssetDatabase.LoadAssetAtPath<Texture2D>(Dir + "/" + texture);
        AssetDatabase.CreateAsset(m, path);
        return m;
    }

    static Transform Bone(GameObject root, string name)
    {
        return root.GetComponentsInChildren<Transform>(true).FirstOrDefault(t => t.name == name); // null when this character has no such part
    }

    static void Build(string file, string name, float x, bool quest, List<string> log)
    {
        if (GameObject.Find(name) != null) { log.Add(name + "：场景里已经有了，没有改动。要重做请先删掉它。"); return; }
        var model = Import(Dir + "/" + file + ".fbx");
        var go = (GameObject)PrefabUtility.InstantiatePrefab(model);
        go.name = name; go.transform.position = new Vector3(x, 0, 0);
        var anim = go.GetComponent<Animator>();
        bool human = anim != null && anim.avatar != null && anim.avatar.isValid && anim.avatar.isHuman;

        var body = go.GetComponentInChildren<SkinnedMeshRenderer>();
        body.sharedMaterials = new[] { Mat("{name}_Body", "{name}_Body.png"), Mat("{name}_Face", "{name}_Face.png") };
        body.localBounds = new Bounds(body.localBounds.center, body.localBounds.size * 1.2f);
        Mesh mesh = body.sharedMesh;

        var d = go.GetComponent<VRCAvatarDescriptor>();
        if (d == null) d = go.AddComponent<VRCAvatarDescriptor>();
        if (go.GetComponent<VRC.Core.PipelineManager>() == null) go.AddComponent<VRC.Core.PipelineManager>();
        d.ViewPosition = new Vector3(0f, {eye_y}f, {eye_z}f);
        d.lipSync = VRC_AvatarDescriptor.LipSyncStyle.VisemeBlendShape;
        d.VisemeSkinnedMesh = body;
        d.VisemeBlendShapes = Visemes.Select(v => "vrc.v_" + v).ToArray();
        d.enableEyeLook = true; // blinking only: the eyes are painted on
        var eye = d.customEyeLookSettings;
        eye.eyelidType = VRCAvatarDescriptor.EyelidType.Blendshapes;
        eye.eyelidsSkinnedMesh = body;
        eye.eyelidsBlendshapes = new[] { mesh.GetBlendShapeIndex("vrc.blink"), -1, -1 };
        d.customEyeLookSettings = eye;

        d.customizeAnimationLayers = true;
        string bodyPath = AnimationUtility.CalculateTransformPath(body.transform, go.transform);
        var fx = Controller(bodyPath);
        d.baseAnimationLayers = new[] { VRCAvatarDescriptor.AnimLayerType.Base, VRCAvatarDescriptor.AnimLayerType.Additive, VRCAvatarDescriptor.AnimLayerType.Gesture, VRCAvatarDescriptor.AnimLayerType.Action, VRCAvatarDescriptor.AnimLayerType.FX }
            .Select(t => { var l = new VRCAvatarDescriptor.CustomAnimLayer(); l.type = t; l.isDefault = t != VRCAvatarDescriptor.AnimLayerType.FX; if (!l.isDefault) { l.isEnabled = true; l.animatorController = fx; } return l; }).ToArray();
        d.specialAnimationLayers = new[] { VRCAvatarDescriptor.AnimLayerType.Sitting, VRCAvatarDescriptor.AnimLayerType.TPose, VRCAvatarDescriptor.AnimLayerType.IKPose }
            .Select(t => { var l = new VRCAvatarDescriptor.CustomAnimLayer(); l.type = t; l.isDefault = true; return l; }).ToArray();
        d.customExpressions = true;
        d.expressionParameters = Parameters();
        d.expressionsMenu = Menu();

        Physics(go, quest);
        EditorUtility.SetDirty(d);
        PrefabUtility.SaveAsPrefabAssetAndConnect(go, Dir + "/" + Gen + "/" + name + ".prefab", InteractionMode.AutomatedAction);

        var missing = d.VisemeBlendShapes.Concat(FaceShapes).Concat(new[] { "vrc.blink" }).Where(s => mesh.GetBlendShapeIndex(s) < 0).ToArray();
        log.Add(name + "：" + (human ? "人形骨骼正常" : "人形骨骼没有认出来，请在 FBX 的 Rig 页点 Configure 检查") + "，" + (missing.Length == 0 ? "表情齐全" : "缺少形态键 " + string.Join(", ", missing)) + "，" + mesh.triangles.Length / 3 + " 个三角面");
    }

    // ---- hair and cloth
    static VRCPhysBoneCollider Capsule(Transform bone, Transform end, float radius)
    {
        var c = bone.gameObject.AddComponent<VRCPhysBoneCollider>();
        Vector3 v = end.localPosition;
        c.shapeType = VRCPhysBoneColliderBase.ShapeType.Capsule;
        c.radius = radius; c.height = v.magnitude + radius; c.position = v * .5f; c.rotation = Quaternion.FromToRotation(Vector3.up, v);
        return c;
    }

    static VRCPhysBone Phys(Transform root, float pull, float spring, float gravity, float immobile, float maxAngle, float radius, bool tip, params VRCPhysBoneCollider[] colliders)
    {
        var p = root.gameObject.AddComponent<VRCPhysBone>();
        p.rootTransform = root;
        p.multiChildType = VRCPhysBoneBase.MultiChildType.Ignore;
        p.pull = pull; p.spring = spring; p.stiffness = 0f; p.gravity = gravity; p.gravityFalloff = 1f; // keep the modelled shape at rest
        p.immobileType = VRCPhysBoneBase.ImmobileType.AllMotion; p.immobile = immobile;
        p.limitType = VRCPhysBoneBase.LimitType.Angle; p.maxAngleX = maxAngle; p.maxAngleZ = maxAngle;
        p.radius = radius;
        p.colliders = colliders.Cast<VRCPhysBoneColliderBase>().ToList();
        if (tip)
        {   // let the last bone of each chain swing too
            Transform t = root;
            while (t.childCount > 0) t = t.GetChild(0);
            p.endpointPosition = t.localPosition * .9f;
        }
        return p;
    }

    static void Physics(GameObject go, bool quest)
    {
        var legs = new[] { "Left", "Right" }.Select(s => Capsule(Bone(go, s + "UpLeg"), Bone(go, s + "Leg"), .065f)).ToArray();
        var none = new VRCPhysBoneCollider[0];
        var chest = quest ? none : new[] { Capsule(Bone(go, "Spine1"), Bone(go, "Neck"), .085f) };
        System.Action<string, float, float, float, float, float, float, bool, VRCPhysBoneCollider[]> sway = (bone, pull, spring, gravity, immobile, angle, radius, tip, hit) => {
            Transform t = Bone(go, bone);
            if (t != null) Phys(t, pull, spring, gravity, immobile, angle, radius, tip, hit);
        };
        foreach (string s in new[] { "L", "R" }) sway("Twintail" + s + "1", .15f, .35f, .25f, .2f, 50f, .02f, true, chest);
        sway("HairLoose", .25f, .3f, .1f, .3f, 35f, 0f, true, none);
        sway("HairRoot", .25f, .3f, .15f, .3f, 35f, .01f, !quest, chest);
        foreach (Transform t in go.GetComponentsInChildren<Transform>(true).Where(t => System.Text.RegularExpressions.Regex.IsMatch(t.name, "^Hair\\d+_1$") && t.parent.name == "Head").Take(quest ? 3 : 8).ToArray())
            Phys(t, .2f, .3f, .2f, .25f, 40f, .01f, true, chest);
        // Quest: no tip on the coat, to stay inside the collision check limit
        sway("CoatRoot", .25f, .25f, .1f, .4f, 45f, .015f, !quest, legs);
        if (quest) return;
        sway("SkirtRoot", .3f, .25f, .05f, .4f, 60f, .012f, true, legs);
        sway("Ahoge1", .3f, .6f, 0f, .2f, 30f, 0f, true, none);
    }

    // ---- expressions
    static VRCExpressionParameters Parameters()
    {
        string path = Dir + "/" + Gen + "/{name}_Parameters.asset";
        var p = AssetDatabase.LoadAssetAtPath<VRCExpressionParameters>(path);
        if (p != null) return p;
        p = ScriptableObject.CreateInstance<VRCExpressionParameters>();
        var face = new VRCExpressionParameters.Parameter(); face.name = "Face"; face.valueType = VRCExpressionParameters.ValueType.Int; face.saved = false; face.defaultValue = 0;
        var hand = new VRCExpressionParameters.Parameter(); hand.name = "GestureFace"; hand.valueType = VRCExpressionParameters.ValueType.Bool; hand.saved = true; hand.defaultValue = 1;
        p.parameters = new[] { face, hand };
        AssetDatabase.CreateAsset(p, path);
        return p;
    }

    static VRCExpressionsMenu Menu()
    {
        string path = Dir + "/" + Gen + "/{name}_Menu.asset";
        var m = AssetDatabase.LoadAssetAtPath<VRCExpressionsMenu>(path);
        if (m != null) return m;
        m = ScriptableObject.CreateInstance<VRCExpressionsMenu>();
        m.controls = new List<VRCExpressionsMenu.Control>();
        for (int i = 0; i <= Faces.Length; i++)
        {
            bool face = i < Faces.Length;
            var c = new VRCExpressionsMenu.Control();
            c.name = face ? Faces[i].Name : "手势表情";
            c.type = VRCExpressionsMenu.Control.ControlType.Toggle;
            c.parameter = new VRCExpressionsMenu.Control.Parameter(); c.parameter.name = face ? "Face" : "GestureFace";
            c.value = face ? i + 1 : 1;
            m.controls.Add(c);
        }
        AssetDatabase.CreateAsset(m, path);
        return m;
    }

    static AnimatorController Controller(string bodyPath)
    {
        string path = Dir + "/" + Gen + "/{name}_FX.controller";
        var c = AssetDatabase.LoadAssetAtPath<AnimatorController>(path);
        if (c != null) return c;
        c = AnimatorController.CreateAnimatorControllerAtPath(path);
        c.AddParameter("Face", AnimatorControllerParameterType.Int);
        c.AddParameter("GestureFace", AnimatorControllerParameterType.Bool);
        c.AddParameter("GestureRight", AnimatorControllerParameterType.Int);
        var sm = c.layers[0].stateMachine;

        var neutral = State(c, sm, bodyPath, new Face("普通", 0, false, false));
        sm.defaultState = neutral;
        Go(sm, neutral).AddCondition(AnimatorConditionMode.Equals, 0, "Face");
        var off = sm.anyStateTransitions[sm.anyStateTransitions.Length - 1];
        off.AddCondition(AnimatorConditionMode.IfNot, 0, "GestureFace");
        for (int g = 0; g < 8; g++)
        {
            if (Faces.Any(f => f.Gesture == g && g > 0)) continue;
            var t = Go(sm, neutral);
            t.AddCondition(AnimatorConditionMode.Equals, 0, "Face"); t.AddCondition(AnimatorConditionMode.Equals, g, "GestureRight");
        }
        for (int i = 0; i < Faces.Length; i++)
        {
            var s = State(c, sm, bodyPath, Faces[i]);
            Go(sm, s).AddCondition(AnimatorConditionMode.Equals, i + 1, "Face");
            if (Faces[i].Gesture == 0) continue;
            var t = Go(sm, s);
            t.AddCondition(AnimatorConditionMode.Equals, 0, "Face"); t.AddCondition(AnimatorConditionMode.If, 0, "GestureFace"); t.AddCondition(AnimatorConditionMode.Equals, Faces[i].Gesture, "GestureRight");
        }
        EditorUtility.SetDirty(c);
        return c;
    }

    static AnimatorStateTransition Go(AnimatorStateMachine sm, AnimatorState to)
    {
        var t = sm.AddAnyStateTransition(to);
        t.hasExitTime = false; t.duration = .06f; t.canTransitionToSelf = false;
        return t;
    }

    static AnimatorState State(AnimatorController c, AnimatorStateMachine sm, string bodyPath, Face f)
    {
        var clip = new AnimationClip(); clip.name = f.Name;
        foreach (string shape in FaceShapes) // every clip writes every shape, so nothing sticks
        {
            float v = f.Shapes.Contains(shape) ? 100f : 0f;
            AnimationUtility.SetEditorCurve(clip, EditorCurveBinding.FloatCurve(bodyPath, typeof(SkinnedMeshRenderer), "blendShape." + shape), AnimationCurve.Constant(0f, 1f / 60f, v));
        }
        AssetDatabase.AddObjectToAsset(clip, c);
        var s = sm.AddState(f.Name);
        s.motion = clip; s.writeDefaultValues = false;
        var tr = s.AddStateMachineBehaviour<VRCAnimatorTrackingControl>(); // no blinking or lip sync on top of a face that uses the same part
        tr.trackingEyes = f.Eyes ? VRC_AnimatorTrackingControl.TrackingType.Animation : VRC_AnimatorTrackingControl.TrackingType.Tracking;
        tr.trackingMouth = f.Mouth ? VRC_AnimatorTrackingControl.TrackingType.Animation : VRC_AnimatorTrackingControl.TrackingType.Tracking;
        return s;
    }
#endif
}
