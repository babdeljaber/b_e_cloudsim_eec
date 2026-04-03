//
//  Scheduler.cpp
//  CloudSim
//
//  Created by ELMOOTAZBELLAH ELNOZAHY on 10/20/24.
//

// original algo

#include "Scheduler.hpp"
#include <algorithm>

static bool migrating = false;
static unsigned active_machines = 16;

struct TaskMemoryEntry {
    TaskId_t id;
    unsigned memory;

    // Overloading the > operator for descending sort
    bool operator>(const TaskMemoryEntry& other) const {
        return memory > other.memory;
    }
};

std::vector<TaskMemoryEntry> task_queue;

void Scheduler::Init() {
    // Find the parameters of the clusters
    // Get the total number of machines
    // For each machine:
    //      Get the type of the machine
    //      Get the memory of the machine
    //      Get the number of CPUs
    //      Get if there is a GPU or not
    // 
    
    
    // testing
    active_machines = Machine_GetTotal();
    SimOutput("Scheduler::Init(): Total number of machines is " + to_string(Machine_GetTotal()), 3);
    SimOutput("Scheduler::Init(): Initializing scheduler", 1);

    //Make sure to clear and clean up the machines and vms before
    //initializing them to prevent stale data from previous runs
    machines.clear();
    vms.clear();
    task_queue.clear();


    for(unsigned i = 0; i < active_machines; i++) {
        // Getting a machine
        // Get that machine's info for the parameters
        MachineId_t machine_id = MachineId_t(i);
        machines.push_back(machine_id);

    }    
    

    if(vms.size() != 0) {
        SimOutput("Scheduler::Init(): VM ids are " + to_string(vms[0]) + " ahd " + to_string(vms[1]), 3);
    }
}

void Scheduler::MigrationComplete(Time_t time, VMId_t vm_id) {
    // Update your data structure. The VM now can receive new tasks
}

void Scheduler::NewTask(Time_t now, TaskId_t task_id) {
    // Get the task parameters
    bool GPU_Capable = IsTaskGPUCapable(task_id);
    unsigned memory = GetTaskMemory(task_id);
    VMType_t vm_type = RequiredVMType(task_id);
    SLAType_t sla_type = RequiredSLA(task_id);
    CPUType_t cpu_type = RequiredCPUType(task_id);
    
    // Decide to attach the task to an existing VM, 
    //      vm.AddTask(taskid, Priority_T priority); or
    // Create a new VM, attach the VM to a machine
    //      VM vm(type of the VM)
    //      vm.Attach(machine_id);
    //      vm.AddTask(taskid, Priority_t priority) or
    // Turn on a machine, create a new VM, attach it to the VM, then add the task
    //
    // Turn on a machine, migrate an existing VM from a loaded machine....
    //
    // Other possibilities as desired

    //We weren't getting the SLA requirements for each task before.
    //Therefore, assign the higher SLA tasks to higher priority.
    if(sla_type == SLA0 || sla_type == SLA1) {
        SetTaskPriority(task_id, HIGH_PRIORITY);
    }
    else if(sla_type == SLA2) {
        SetTaskPriority(task_id, MID_PRIORITY);
    }
    else {
        SetTaskPriority(task_id, LOW_PRIORITY);
    }

    unsigned fewest_tasks = 0xFFFFFFFF; //placeholder
    // unsigned highest_leftover_mem = -1;
    int best_vm = -1; //placeholder
    bool best_has_gpu = false;
    //First look for best VM to put task in
    for (int i = 0; i < vms.size(); i++) {
        //Get the VMs info
        VMInfo_t vm_info = VM_GetInfo(vms[i]);

        //Check compatibility between CPU and VM type
        if (vm_info.cpu != cpu_type || vm_info.vm_type != vm_type) {
            //If it's not compatible, skip it
            continue;
        }

        //Look at machine's info. 
        MachineInfo_t machine_info = Machine_GetInfo(VM_GetInfo(vms[i]).machine_id);
        if (machine_info.s_state != S0 || machine_info.memory_used + memory > machine_info.memory_size) {
            //If it's asleep, or overcommitted, skip it. It's obviously not the best
            continue;
        }

        if (machine_info.active_tasks >= machine_info.num_cpus) continue;

        bool has_gpu = machine_info.gpus;

        if (best_vm == -1 ||
            (GPU_Capable && has_gpu && !best_has_gpu) ||
            (has_gpu == best_has_gpu && machine_info.active_tasks < fewest_tasks)) {
            best_vm = i;
            fewest_tasks = machine_info.active_tasks;
            best_has_gpu = has_gpu;
        }
    }

    if (best_vm != -1) {
        //There was a VM deemed compatible, thus add the task to that VM
        VM_AddTask(vms[best_vm], task_id, (Priority_t) GetTaskPriority(task_id));
        return;
    }

    //Otherwise, there's no compatible VM. Create one on machine that is least loaded
    fewest_tasks = 0xFFFFFFFF; //placeholder, reset
    // highest_leftover_mem = -1;
    MachineId_t best_machine = 0xFFFFFFFF; //placeholder
    best_has_gpu = false;
    for (int i = 0; i < machines.size(); i++) {
        //Get the machine's info
        MachineInfo_t machine_info = Machine_GetInfo(machines[i]);

        //Check compatibility between CPU and VM type
        if (machine_info.cpu != cpu_type || machine_info.s_state != S0 || machine_info.memory_used + memory + VM_MEMORY_OVERHEAD> machine_info.memory_size) {
            //If it's not compatible, or asleep, or overcommitted, skip it
            continue;
        }

        if (machine_info.active_tasks >= machine_info.num_cpus) continue;

        bool has_gpu = machine_info.gpus;

        if (best_vm == -1 ||
            (GPU_Capable && has_gpu && !best_has_gpu) ||
            (has_gpu == best_has_gpu && machine_info.active_tasks < fewest_tasks)) {
            best_machine = machines[i];
            fewest_tasks = machine_info.active_tasks;
            best_has_gpu = has_gpu;
        }
    }

    //There was a best machine that was found
    if (best_machine != 0xFFFFFFFF) {
        //Create the VM on this machine
        VMId_t new_vm = VM_Create(vm_type, cpu_type);
        vms.push_back(new_vm); //Add VM to list of VMs

        VM_Attach(new_vm, best_machine);

        //Add the task to the newly attached VM
        VM_AddTask(new_vm, task_id, (Priority_t) GetTaskPriority(task_id));
        return;
    }
    

    //If we reach this point, nothing is available, so we have to queue the task
    task_queue.push_back({task_id, memory});
    std::sort(task_queue.begin(), task_queue.end(), std::greater<TaskMemoryEntry>());
}

void Scheduler::PeriodicCheck(Time_t now) {
    // This method should be called from SchedulerCheck()
    // SchedulerCheck is called periodically by the simulator to allow you to monitor, make decisions, adjustments, etc.
    // Unlike the other invocations of the scheduler, this one doesn't report any specific event
    // Recommendation: Take advantage of this function to do some monitoring and adjustments as necessary

    if (task_queue.size() == 0) {
        //No tasks waiting, so nothing to do
        return;
    }

    bool working = true; //Flag to indicate if we were able to assign a task in this check. If not, we should stop trying to assign tasks until the next check to avoid infinite loops
    while (task_queue.size() > 0 && working) {
        working = false; //Assume we won't be able to assign a task until we do
        // Get the task parameters
        TaskId_t task_id = task_queue[0].id;
        unsigned memory = GetTaskMemory(task_id);
        VMType_t vm_type = RequiredVMType(task_id);
        SLAType_t sla_type = RequiredSLA(task_id);
        CPUType_t cpu_type = RequiredCPUType(task_id);
        bool GPU_Capable = IsTaskGPUCapable(task_id);

        //We weren't getting the SLA requirements for each task before.
        //Therefore, assign the higher SLA tasks to higher priority.
        if(sla_type == SLA0 || sla_type == SLA1) {
            SetTaskPriority(task_id, HIGH_PRIORITY);
        }
        else if(sla_type == SLA2) {
            SetTaskPriority(task_id, MID_PRIORITY);
        }
        else {
            SetTaskPriority(task_id, LOW_PRIORITY);
        }

        // VM PORTION!
        unsigned fewest_tasks = 0xFFFFFFFF; //placeholder
        // unsigned highest_leftover_mem = -1;
        int best_vm = -1; //placeholder
        bool best_has_gpu = false;
        //First look for best VM to put task in
        for (int i = 0; i < vms.size(); i++) {
            //Get the VMs info
            VMInfo_t vm_info = VM_GetInfo(vms[i]);

            //Check compatibility between CPU and VM type
            if (vm_info.cpu != cpu_type || vm_info.vm_type != vm_type) {
                //If it's not compatible, skip it
                continue;
            }

            //Look at machine's info. 
            MachineInfo_t machine_info = Machine_GetInfo(VM_GetInfo(vms[i]).machine_id); //Look at the machine that the VM is attached to
            if (machine_info.s_state != S0 || machine_info.memory_used + memory > machine_info.memory_size) {
                //If it's asleep, or overcommitted, skip it. It's obviously not the best
                continue;
            }

            if (machine_info.active_tasks >= machine_info.num_cpus) continue;

            bool has_gpu = machine_info.gpus;

            if (best_vm == -1 ||
                (GPU_Capable && has_gpu && !best_has_gpu) ||
                (has_gpu == best_has_gpu && machine_info.active_tasks < fewest_tasks)) {
                best_vm = i;
                fewest_tasks = machine_info.active_tasks;
                best_has_gpu = has_gpu;
            }

        }

        if (best_vm != -1) {
            //There was a VM deemed compatible, thus add the task to that VM
            VM_AddTask(vms[best_vm], task_id, (Priority_t) GetTaskPriority(task_id));
            task_queue.erase(task_queue.begin());
            working = true; //We were able to assign a task, so we should check if we can assign another
            continue;
        }

        // MACHINE PORTION!
        fewest_tasks = 0xFFFFFFFF; //placeholder, reset
        // highest_leftover_mem = -1;
        MachineId_t best_machine = 0xFFFFFFFF; //placeholder
        best_has_gpu = false;
        for (int i = 0; i < machines.size(); i++) {
            //Get the machine's info
            MachineInfo_t machine_info = Machine_GetInfo(machines[i]);

            //Check compatibility between CPU and VM type
            if (machine_info.cpu != cpu_type || machine_info.s_state != S0 || machine_info.memory_used + memory + VM_MEMORY_OVERHEAD > machine_info.memory_size) {
                //If it's not compatible, or asleep, or overcommitted, skip it
                continue;
            }

            if (machine_info.active_tasks >= machine_info.num_cpus) continue;

            bool has_gpu = machine_info.gpus;

            if (best_vm == -1 ||
                (GPU_Capable && has_gpu && !best_has_gpu) ||
                (has_gpu == best_has_gpu && machine_info.active_tasks < fewest_tasks)) {
                best_machine = machines[i];
                fewest_tasks = machine_info.active_tasks;
                best_has_gpu = has_gpu;
            }
        }

        //There was a best machine that was found
        if (best_machine != 0xFFFFFFFF) {
            //Create the VM on this machine
            VMId_t new_vm = VM_Create(vm_type, cpu_type);
            vms.push_back(new_vm); //Add VM to list of VMs

            VM_Attach(new_vm, best_machine);

            //Add the task to the newly attached VM
            VM_AddTask(new_vm, task_id, (Priority_t) GetTaskPriority(task_id));
            
            //New: Remove the task from the queue
            task_queue.erase(task_queue.begin());

            working = true; //We were able to assign a task, so we should check if we can assign another
            continue;
        }

        //Case where we weren't able to assign a task
        //Machines asleep? Wake up a machine that can fit the task and let it be assigned in the next check
        for (int i = 0; i < machines.size(); i++) {
            MachineInfo_t machine_info = Machine_GetInfo(machines[i]);
            if (machine_info.cpu != cpu_type || machine_info.s_state == S0) {
                continue;
            }
            if (machine_info.memory_used + memory + VM_MEMORY_OVERHEAD > machine_info.memory_size) {
                continue;
            }
            Machine_SetState(machines[i], S0);
            break;
        }
    }

}

void Scheduler::Shutdown(Time_t time) {
    // Do your final reporting and bookkeeping here.
    // Report about the total energy consumed
    // Report about the SLA compliance
    // Shutdown everything to be tidy :-)
    for(auto & vm: vms) {
        VM_Shutdown(vm);
    }
    SimOutput("SimulationComplete(): Finished!", 4);
    SimOutput("SimulationComplete(): Time is " + to_string(time), 4);
}

void Scheduler::TaskComplete(Time_t now, TaskId_t task_id) {
    // Do any bookkeeping necessary for the data structures
    // Decide if a machine is to be turned off, slowed down, or VMs to be migrated according to your policy
    // This is an opportunity to make any adjustments to optimize performance/energy
    SimOutput("Scheduler::TaskComplete(): Task " + to_string(task_id) + " is complete at " + to_string(now), 4);
}

// Public interface below

static Scheduler Scheduler;

void InitScheduler() {
    SimOutput("InitScheduler(): Initializing scheduler", 4);
    Scheduler.Init();
}

void HandleNewTask(Time_t time, TaskId_t task_id) {
    SimOutput("HandleNewTask(): Received new task " + to_string(task_id) + " at time " + to_string(time), 4);
    Scheduler.NewTask(time, task_id);
}

void HandleTaskCompletion(Time_t time, TaskId_t task_id) {
    SimOutput("HandleTaskCompletion(): Task " + to_string(task_id) + " completed at time " + to_string(time), 4);
    Scheduler.TaskComplete(time, task_id);
}

void MemoryWarning(Time_t time, MachineId_t machine_id) {
    // The simulator is alerting you that machine identified by machine_id is overcommitted
    SimOutput("MemoryWarning(): Overflow at " + to_string(machine_id) + " was detected at time " + to_string(time), 0);
}

void MigrationDone(Time_t time, VMId_t vm_id) {
    // The function is called on to alert you that migration is complete
    SimOutput("MigrationDone(): Migration of VM " + to_string(vm_id) + " was completed at time " + to_string(time), 4);
    Scheduler.MigrationComplete(time, vm_id);
    migrating = false;
}

void SchedulerCheck(Time_t time) {
    // This function is called periodically by the simulator, no specific event
    SimOutput("SchedulerCheck(): SchedulerCheck() called at " + to_string(time), 4);
    Scheduler.PeriodicCheck(time);
    // static unsigned counts = 0;
    // counts++;
    // if(counts == 10) {
    //     migrating = true;
    //     VM_Migrate(1, 9);
    // }
}

void SimulationComplete(Time_t time) {
    // This function is called before the simulation terminates Add whatever you feel like.
    cout << "SLA violation report" << endl;
    cout << "SLA0: " << GetSLAReport(SLA0) << "%" << endl;
    cout << "SLA1: " << GetSLAReport(SLA1) << "%" << endl;
    cout << "SLA2: " << GetSLAReport(SLA2) << "%" << endl;     // SLA3 do not have SLA violation issues
    cout << "Total Energy " << Machine_GetClusterEnergy() << "KW-Hour" << endl;
    cout << "Simulation run finished in " << double(time)/1000000 << " seconds" << endl;
    SimOutput("SimulationComplete(): Simulation finished at time " + to_string(time), 4);
    
    Scheduler.Shutdown(time);
}

void SLAWarning(Time_t time, TaskId_t task_id) {
    
}

void StateChangeComplete(Time_t time, MachineId_t machine_id) {
    // Called in response to an earlier request to change the state of a machine
}

