allprojects {
    repositories {
        // 国内直连谷歌的仓库很慢，构建前设 PN_MAVEN_MIRROR=1 先走阿里云镜像。
        if (System.getenv("PN_MAVEN_MIRROR") == "1") {
            for (repo in listOf("google", "public", "gradle-plugin")) maven("https://maven.aliyun.com/repository/$repo")
        }
        google()
        mavenCentral()
    }
}

val newBuildDir: Directory =
    rootProject.layout.buildDirectory
        .dir("../../build")
        .get()
rootProject.layout.buildDirectory.value(newBuildDir)

subprojects {
    val newSubprojectBuildDir: Directory = newBuildDir.dir(project.name)
    project.layout.buildDirectory.value(newSubprojectBuildDir)
}
subprojects {
    project.evaluationDependsOn(":app")
}

tasks.register<Delete>("clean") {
    delete(rootProject.layout.buildDirectory)
}
